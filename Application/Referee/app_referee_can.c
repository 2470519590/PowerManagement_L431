#include "app_referee_can.h"
#include "app_armor_enum.h"
#include "bsp_can.h"
#include "bsp_time.h"
#include <stddef.h>
#include <string.h>

#define APP_REFEREE_CAN_GUN_QUERY_ID 0x231U
#define APP_REFEREE_CAN_GUN_QUERY_PERIOD_MS 100U
#define APP_REFEREE_CAN_GUN_QUERY_FIRST_MS 110U
#define APP_REFEREE_CAN_ARMOR_QUERY_PERIOD_MS 25U
#define APP_REFEREE_CAN_GUN_HEAT_COMMAND_ID 0x233U
#define APP_REFEREE_CAN_GUN_HEAT_COMMAND 0x03U
#define APP_REFEREE_CAN_STRONG_FAULT_ID 0x210U
#define APP_REFEREE_CAN_WEAK_FAULT_ID 0x211U
#define APP_REFEREE_CAN_BOOT_ID 0x212U
#define APP_REFEREE_CAN_CALIBRATION_ACK_ID 0x221U
#define APP_REFEREE_CAN_SHOT_EVENT_ID 0x230U
#define APP_REFEREE_CAN_STATUS_ID 0x232U
#define APP_REFEREE_CAN_CONTROL_ACK_ID 0x234U
#define APP_ARMOR_OFFSET_RESET_CAUSE 0u
#define APP_ARMOR_OFFSET_FAULT_STATUS 1u
#define APP_ARMOR_OFFSET_INIT_DONE 2u
#define APP_ARMOR_OFFSET_HIT_EVENT 3u
#define APP_ARMOR_OFFSET_STATUS_QUERY 4u
#define APP_ARMOR_OFFSET_STATUS_REPLY 5u
#define APP_ARMOR_OFFSET_CONTROL_ACK 7u
#define APP_ARMOR_OFFSET_NODE_ID_QUERY 8u
#define APP_ARMOR_OFFSET_NODE_ID_REPLY 9u
#define APP_ARMOR_OFFSET_HIT_ACK 10u
#define APP_ARMOR_ID_QUERY_TIMEOUT_MS 100u
/* A board is polled every 100 ms.  Do not let one delayed reply use the same
 * 300 ms threshold as its LED communication-lost indicator: that used to
 * trigger a full re-enumeration which itself stopped every board's polling. */
#define APP_REFEREE_CAN_NODE_OFFLINE_MS 1000u
#define APP_REFEREE_CAN_GUN_CONTROL_RETRY_MS 100u
#define APP_REFEREE_CAN_GUN_CONTROL_BACKOFF_MS 1000u
#define APP_ARMOR_STARTUP_HIT_THRESHOLD 700000UL
#define APP_ARMOR_STARTUP_THRESHOLD_RETRY_MS 100U
#define APP_ARMOR_STARTUP_THRESHOLD_TX_RETRY_MS 20U
#define APP_ARMOR_STARTUP_THRESHOLD_MAX_ATTEMPTS 5U

APP_RefereeCanMonitor_t referee_can_monitor;
static volatile uint32_t referee_elapsed_ms;
static uint32_t referee_next_gun_query_ms;
static uint32_t referee_last_armor_query_ms;
static uint8_t referee_armor_query_node;
static APP_ArmorIdQuery_t referee_armor_id_query;
static APP_ArmorThresholdRequest_t referee_armor_threshold_request;
static uint8_t referee_armor_threshold_sequence;
static uint8_t referee_startup_threshold_active;
static uint8_t referee_startup_threshold_done[APP_ARMOR_ENUM_NODE_COUNT];
static uint8_t referee_startup_threshold_pending;
static uint8_t referee_startup_threshold_node;
static uint8_t referee_startup_threshold_sequence;
static uint8_t referee_startup_threshold_attempts;
static uint32_t referee_startup_threshold_next_ms;
typedef struct
{
  uint8_t pending;
  uint8_t heat;
  uint8_t attempts;
  uint32_t next_attempt_ms;
} APP_GunHeatSync_t;
static APP_GunHeatSync_t referee_gun_heat_sync;
static uint8_t referee_gun_network_profile;
static uint8_t referee_gun_led_pending = 1U;
static uint32_t referee_gun_led_due;

void APP_RefereeCan_RequestGunNetworkProfile(uint8_t profile)
{
  if (profile > 2U) return;
  if (referee_gun_network_profile == profile && referee_gun_led_pending == 0U) return;
  referee_gun_network_profile = profile;
  referee_gun_led_pending = 1U;
  referee_gun_led_due = referee_elapsed_ms;
}

static void APP_RefereeCan_ProcessGunLed(uint32_t now)
{
  uint8_t data[8] = {0};
  if (referee_gun_heat_sync.pending != 0U || referee_gun_led_pending == 0U ||
      (int32_t)(now - referee_gun_led_due) < 0) return;
  data[0] = referee_gun_network_profile == 0U ? 0x00U :
            (referee_gun_network_profile == 1U ? 0x1FU : 0x10U);
  (void)BSP_Can_Send(0x233U, data, sizeof(data));
  referee_gun_led_due = now + 100U;
}
static volatile uint8_t referee_maintenance_silent;

static void APP_RefereeCan_Tick1ms(void) { referee_elapsed_ms++; }
static uint16_t APP_RefereeCan_ReadLe16(const uint8_t *d) { return (uint16_t)((uint16_t)d[0] | ((uint16_t)d[1] << 8U)); }
static uint32_t APP_RefereeCan_ReadLe32(const uint8_t *d) { return (uint32_t)d[0] | ((uint32_t)d[1] << 8U) | ((uint32_t)d[2] << 16U) | ((uint32_t)d[3] << 24U); }
static uint32_t APP_RefereeCan_ReadLe24(const uint8_t *d) { return (uint32_t)d[0] | ((uint32_t)d[1] << 8U) | ((uint32_t)d[2] << 16U); }

static uint8_t APP_RefereeCan_ProcessStartupArmorThreshold(uint32_t now)
{
  uint8_t node;
  uint8_t data[8] = {0U};
  uint16_t id;

  if (referee_startup_threshold_active == 0U ||
      APP_ArmorEnum_IsReady() == 0U || APP_ArmorEnum_ActiveNodeCount() == 0U)
  {
    return 0U;
  }

  if (referee_startup_threshold_pending != 0U)
  {
    if ((int32_t)(now - referee_startup_threshold_next_ms) < 0)
    {
      return 0U;
    }
    if (referee_startup_threshold_attempts >= APP_ARMOR_STARTUP_THRESHOLD_MAX_ATTEMPTS)
    {
      referee_startup_threshold_pending = 0U;
      referee_startup_threshold_done[referee_startup_threshold_node - 1U] = 1U;
    }
  }

  if (referee_startup_threshold_pending == 0U)
  {
    for (node = 1U; node <= APP_ARMOR_ENUM_NODE_COUNT; node++)
    {
      if (APP_ArmorEnum_IsNodeAssigned(node) != 0U &&
          referee_startup_threshold_done[node - 1U] == 0U)
      {
        referee_startup_threshold_node = node;
        referee_startup_threshold_attempts = 0U;
        referee_startup_threshold_sequence++;
        if (referee_startup_threshold_sequence == 0U)
        {
          referee_startup_threshold_sequence = 1U;
        }
        referee_startup_threshold_pending = 1U;
        break;
      }
    }
  }

  if (referee_startup_threshold_pending == 0U)
  {
    referee_startup_threshold_active = 0U;
    return 0U;
  }

  data[0] = APP_ARMOR_PARAM_P04_THR_HIT;
  data[1] = (uint8_t)APP_ARMOR_STARTUP_HIT_THRESHOLD;
  data[2] = (uint8_t)(APP_ARMOR_STARTUP_HIT_THRESHOLD >> 8U);
  data[3] = (uint8_t)(APP_ARMOR_STARTUP_HIT_THRESHOLD >> 16U);
  data[4] = (uint8_t)(APP_ARMOR_STARTUP_HIT_THRESHOLD >> 24U);
  data[6] = referee_startup_threshold_sequence;
  id = APP_ArmorEnum_BusinessId(referee_startup_threshold_node,
                                APP_ARMOR_OFFSET_PARAM_SET);
  if (id != 0U && BSP_Can_Send(id, data, sizeof(data)) != 0U)
  {
    referee_startup_threshold_attempts++;
    referee_startup_threshold_next_ms = now + APP_ARMOR_STARTUP_THRESHOLD_RETRY_MS;
  }
  else
  {
    referee_startup_threshold_attempts++;
    referee_startup_threshold_next_ms = now + APP_ARMOR_STARTUP_THRESHOLD_TX_RETRY_MS;
  }
  return 1U;
}

static void APP_RefereeCan_SendHitAck(uint8_t node_id, uint8_t sequence)
{
  uint8_t data = sequence;
  uint16_t id = APP_ArmorEnum_BusinessId(node_id, APP_ARMOR_OFFSET_HIT_ACK);
  if (id != 0U) (void)BSP_Can_Send(id, &data, 1U);
}

static void APP_RefereeCan_SyncArmorNodes(void)
{
  APP_ArmorNodeMonitor_t synchronized[APP_ARMOR_ENUM_NODE_COUNT] = {0};
  uint8_t i;
  uint8_t j;
  referee_can_monitor.armor_enum_ready = APP_ArmorEnum_IsReady();
  /* Publish each acknowledged slot immediately, preserving history by UID. */
  for (i = 0u; i < APP_ARMOR_ENUM_NODE_COUNT; i++)
  {
    if (armor_enum_diag.nodes[i].node_id == 0U) continue;
    for (j = 0u; j < APP_ARMOR_ENUM_NODE_COUNT; j++)
    {
      if (referee_can_monitor.armor_nodes[j].node_id != 0U &&
          memcmp(referee_can_monitor.armor_nodes[j].uid, armor_enum_diag.nodes[i].uid,
                 APP_ARMOR_ENUM_UID_BYTES) == 0)
      {
        synchronized[i] = referee_can_monitor.armor_nodes[j];
        break;
      }
    }
    memcpy(synchronized[i].uid, armor_enum_diag.nodes[i].uid, APP_ARMOR_ENUM_UID_BYTES);
    synchronized[i].node_id = armor_enum_diag.nodes[i].node_id;
  }
  memcpy(referee_can_monitor.armor_nodes, synchronized, sizeof(synchronized));
}

static void APP_RefereeCan_UpdateOnlineState(uint32_t now)
{
  uint8_t i;
  if (referee_can_monitor.gun_online != 0U &&
      (uint32_t)(now - referee_can_monitor.last_rx_tick) > APP_REFEREE_CAN_NODE_OFFLINE_MS)
  {
    referee_can_monitor.gun_online = 0U;
  }
  for (i = 0U; i < APP_ARMOR_ENUM_NODE_COUNT; i++)
  {
    APP_ArmorNodeMonitor_t *m = &referee_can_monitor.armor_nodes[i];
    if (m->online != 0U &&
        (uint32_t)(now - m->last_rx_tick) > APP_REFEREE_CAN_NODE_OFFLINE_MS)
    {
      m->online = 0U;
      APP_ArmorEnum_MarkOffline((uint8_t)(i + 1U));
    }
  }
}

static void APP_RefereeCan_ProcessGunHeatSync(uint32_t now)
{
  uint8_t data[8] = {0U};
  uint32_t retry_ms;
  if (referee_gun_heat_sync.pending == 0U ||
      (int32_t)(now - referee_gun_heat_sync.next_attempt_ms) < 0)
  {
    return;
  }
  data[0] = APP_REFEREE_CAN_GUN_HEAT_COMMAND;
  data[1] = referee_gun_heat_sync.heat;
  (void)BSP_Can_Send(APP_REFEREE_CAN_GUN_HEAT_COMMAND_ID, data, sizeof(data));
  if (referee_gun_heat_sync.attempts < 255U) referee_gun_heat_sync.attempts++;
  retry_ms = (referee_gun_heat_sync.attempts < 3U) ?
             APP_REFEREE_CAN_GUN_CONTROL_RETRY_MS : APP_REFEREE_CAN_GUN_CONTROL_BACKOFF_MS;
  referee_gun_heat_sync.next_attempt_ms = now + retry_ms;
}

static void APP_RefereeCan_HandleMaintenance(const BSP_CanFrame_t *frame)
{
  uint8_t reply[8] = { APP_REFEREE_CAN_MAINT_ACK_MAGIC, 0U, 0U, 0U, 0U, 0U, 0U, 0U };
  uint8_t enter;
  if (frame->standard_id != APP_REFEREE_CAN_MAINT_CMD_ID || frame->dlc != 8U ||
      frame->data[0] != APP_REFEREE_CAN_MAINT_MAGIC ||
      (frame->data[2] != APP_REFEREE_CAN_MAINT_ENTER && frame->data[2] != APP_REFEREE_CAN_MAINT_EXIT)) return;
  enter = frame->data[2];
  reply[1] = frame->data[1];
  reply[2] = enter;
  reply[3] = 0U;
  /* Enter takes effect before the ACK, so no periodic CAN frame can be
     queued after the host receives confirmation. Exit is acknowledged while
     still silent, then normal scheduling resumes on the next task pass. */
  if (enter != 0U) referee_maintenance_silent = 1U;
  (void)BSP_Can_Send(APP_REFEREE_CAN_MAINT_ACK_ID, reply, sizeof(reply));
  if (enter == 0U) referee_maintenance_silent = 0U;
}

static uint8_t APP_RefereeCan_HandleArmorFrame(const BSP_CanFrame_t *frame, uint32_t rx_tick)
{
  int8_t node;
  APP_ArmorNodeMonitor_t *m;
  /* Accept business frames only from the committed current mapping. */
  if (APP_ArmorEnum_ActiveNodeCount() == 0U) return 0U;
  node = APP_ArmorEnum_NodeFromBusinessId(frame->standard_id, APP_ARMOR_OFFSET_RESET_CAUSE);
  if (frame->standard_id >= APP_ARMOR_BUSINESS_BASE_ID &&
      frame->standard_id < APP_ARMOR_BUSINESS_BASE_ID + APP_ARMOR_ENUM_NODE_COUNT * APP_ARMOR_BUSINESS_STRIDE &&
      !APP_ArmorEnum_IsNodeAssigned((uint8_t)((frame->standard_id - APP_ARMOR_BUSINESS_BASE_ID) / APP_ARMOR_BUSINESS_STRIDE + 1U))) return 0U;
  if (node >= 1 && frame->dlc == 1U) { m = &referee_can_monitor.armor_nodes[(uint8_t)(node - 1)]; m->reset_cause = frame->data[0]; m->hit_sequence_valid = 0U; m->online = 1U; m->last_rx_tick = rx_tick; return 1U; }
  node = APP_ArmorEnum_NodeFromBusinessId(frame->standard_id, APP_ARMOR_OFFSET_FAULT_STATUS);
  if (node >= 1 && frame->dlc == 2U) { m = &referee_can_monitor.armor_nodes[(uint8_t)(node - 1)]; m->fault_flags = APP_RefereeCan_ReadLe16(frame->data); m->online = 1U; m->last_rx_tick = rx_tick; return 1U; }
  node = APP_ArmorEnum_NodeFromBusinessId(frame->standard_id, APP_ARMOR_OFFSET_INIT_DONE);
  if (node >= 1 && frame->dlc == 0U) { m = &referee_can_monitor.armor_nodes[(uint8_t)(node - 1)]; m->boot_received = 1U; m->hit_sequence_valid = 0U; m->online = 1U; m->last_rx_tick = rx_tick; return 1U; }
  node = APP_ArmorEnum_NodeFromBusinessId(frame->standard_id, APP_ARMOR_OFFSET_HIT_EVENT);
  if (node >= 1 && frame->dlc == 8U)
  {
    m = &referee_can_monitor.armor_nodes[(uint8_t)(node - 1)];
    m->online = 1U; m->last_rx_tick = rx_tick;
    /* HIT v2: seq, channel, intensity, force[2], peak[3].  A repeated
     * sequence is acknowledged again but must never deduct HP twice. */
    if (m->hit_sequence_valid == 0U || m->last_hit_sequence != frame->data[0])
    {
      m->last_hit_sequence = frame->data[0]; m->hit_sequence_valid = 1U;
      m->last_hit_channel = frame->data[1]; m->last_hit_intensity = frame->data[2];
      m->last_hit_force_01n = APP_RefereeCan_ReadLe16(&frame->data[3]);
      m->last_hit_sum_peak = APP_RefereeCan_ReadLe24(&frame->data[5]);
      m->hit_event_count++;
    }
    APP_RefereeCan_SendHitAck((uint8_t)node, frame->data[0]);
    return 1U;
  }
  node = APP_ArmorEnum_NodeFromBusinessId(frame->standard_id, APP_ARMOR_OFFSET_STATUS_REPLY);
  if (node >= 1 && frame->dlc == 8U) { m = &referee_can_monitor.armor_nodes[(uint8_t)(node - 1)]; m->state = frame->data[0]; m->reset_cause = frame->data[1]; m->fault_flags = APP_RefereeCan_ReadLe16(&frame->data[2]); m->temperature_fault_flags = APP_RefereeCan_ReadLe16(&frame->data[4]); m->can_health = frame->data[6]; m->online = 1U; m->last_rx_tick = rx_tick; return 1U; }
  node = APP_ArmorEnum_NodeFromBusinessId(frame->standard_id, APP_ARMOR_OFFSET_CONTROL_ACK);
  if (node >= 1 && frame->dlc == 8U) { m = &referee_can_monitor.armor_nodes[(uint8_t)(node - 1)]; m->control_ack_command = frame->data[0]; m->control_ack_parameter = frame->data[1]; m->control_ack_received = 1U; m->online = 1U; m->last_rx_tick = rx_tick; return 1U; }
  node = APP_ArmorEnum_NodeFromBusinessId(frame->standard_id, APP_ARMOR_OFFSET_PARAM_ACK);
  if (node >= 1 && frame->dlc == 8U)
  {
    m = &referee_can_monitor.armor_nodes[(uint8_t)(node - 1)];
    m->online = 1U; m->last_rx_tick = rx_tick;
    if (referee_armor_threshold_request.status == APP_ARMOR_THRESHOLD_PENDING &&
        referee_armor_threshold_request.requested_node_id == (uint8_t)node &&
        frame->data[0] == APP_ARMOR_PARAM_P04_THR_HIT &&
        frame->data[6] == referee_armor_threshold_request.sequence)
    {
      referee_armor_threshold_request.result = frame->data[1];
      referee_armor_threshold_request.applied_value = APP_RefereeCan_ReadLe32(&frame->data[2]);
      referee_armor_threshold_request.status = (frame->data[1] == 0U) ?
          APP_ARMOR_THRESHOLD_OK : APP_ARMOR_THRESHOLD_REJECTED;
    }
    if (referee_startup_threshold_pending != 0U &&
        referee_startup_threshold_node == (uint8_t)node &&
        frame->data[0] == APP_ARMOR_PARAM_P04_THR_HIT &&
        frame->data[6] == referee_startup_threshold_sequence &&
        frame->data[1] == 0U &&
        APP_RefereeCan_ReadLe32(&frame->data[2]) == APP_ARMOR_STARTUP_HIT_THRESHOLD)
    {
      referee_startup_threshold_done[node - 1U] = 1U;
      referee_startup_threshold_pending = 0U;
    }
    return 1U;
  }
  node = APP_ArmorEnum_NodeFromBusinessId(frame->standard_id, APP_ARMOR_OFFSET_NODE_ID_REPLY);
  if (node >= 1 && frame->dlc == 8U)
  {
    uint32_t token = APP_RefereeCan_ReadLe32(frame->data) >> 8U;
    uint16_t crc = APP_RefereeCan_ReadLe16(&frame->data[4]);
    m = &referee_can_monitor.armor_nodes[(uint8_t)(node - 1)];
    m->online = 1U; m->last_rx_tick = rx_tick;
    if (referee_armor_id_query.status == APP_ARMOR_ID_QUERY_PENDING &&
        referee_armor_id_query.requested_node_id == (uint8_t)node)
    {
      referee_armor_id_query.reply_node_id = frame->data[0];
      referee_armor_id_query.reply_token = token;
      referee_armor_id_query.reply_uid_crc16 = crc;
      if (frame->data[0] == (uint8_t)node &&
          token == armor_enum_diag.nodes[(uint8_t)(node - 1)].token &&
          crc == armor_enum_diag.nodes[(uint8_t)(node - 1)].uid_crc16)
      {
        referee_armor_id_query.status = APP_ARMOR_ID_QUERY_OK;
      }
      else
      {
        referee_armor_id_query.status = APP_ARMOR_ID_QUERY_MISMATCH;
      }
    }
    return 1U;
  }
  return 0U;
}

static void APP_RefereeCan_HandleFrame(const BSP_CanFrame_t *frame, uint32_t rx_tick)
{
  uint8_t valid = 0U;
  if (frame == NULL) return;
  if (frame->standard_id == APP_REFEREE_CAN_MAINT_CMD_ID)
  {
    APP_RefereeCan_HandleMaintenance(frame);
    return;
  }
  if (APP_ArmorEnum_OnFrame(frame, referee_elapsed_ms) != 0U)
  {
    APP_RefereeCan_SyncArmorNodes();
    if (frame->standard_id == APP_ARMOR_ENUM_ID_ACK && frame->dlc == 8U &&
        frame->data[0] == armor_enum_diag.session &&
        frame->data[7] == 0xA5U && APP_ArmorEnum_IsNodeAssigned(frame->data[1]) &&
        APP_RefereeCan_ReadLe24(&frame->data[2]) == armor_enum_diag.nodes[frame->data[1] - 1U].token &&
        APP_RefereeCan_ReadLe16(&frame->data[5]) == armor_enum_diag.nodes[frame->data[1] - 1U].uid_crc16)
    {
      APP_ArmorNodeMonitor_t *m = &referee_can_monitor.armor_nodes[frame->data[1] - 1U];
      m->online = 1U;
      m->last_rx_tick = rx_tick;
    }
    return;
  }
  if (APP_RefereeCan_HandleArmorFrame(frame, rx_tick) != 0U) { referee_can_monitor.received_frame_count++; return; }
  switch (frame->standard_id)
  {
    case APP_REFEREE_CAN_STRONG_FAULT_ID: if (frame->dlc == 1U) { referee_can_monitor.strong_fault_mask = frame->data[0]; valid = 1U; } break;
    case APP_REFEREE_CAN_WEAK_FAULT_ID: if (frame->dlc == 1U) { referee_can_monitor.weak_fault_mask = frame->data[0]; valid = 1U; } break;
    case APP_REFEREE_CAN_BOOT_ID: if (frame->dlc == 0U) { referee_can_monitor.boot_received = 1U; valid = 1U; } break;
    case APP_REFEREE_CAN_CALIBRATION_ACK_ID: if (frame->dlc == 8U) { referee_can_monitor.calibration_front_before = APP_RefereeCan_ReadLe16(&frame->data[0]); referee_can_monitor.calibration_front_after = APP_RefereeCan_ReadLe16(&frame->data[2]); referee_can_monitor.calibration_rear_before = APP_RefereeCan_ReadLe16(&frame->data[4]); referee_can_monitor.calibration_rear_after = APP_RefereeCan_ReadLe16(&frame->data[6]); referee_can_monitor.calibration_ack_received = 1U; valid = 1U; } break;
    case APP_REFEREE_CAN_SHOT_EVENT_ID:
    case APP_REFEREE_CAN_STATUS_ID: if (frame->dlc == 8U) { uint32_t reported_shot_count = APP_RefereeCan_ReadLe32(&frame->data[0]); if (frame->standard_id == APP_REFEREE_CAN_SHOT_EVENT_ID && reported_shot_count > referee_can_monitor.shot_count) referee_can_monitor.shot_event_count++; referee_can_monitor.shot_count = reported_shot_count; referee_can_monitor.last_speed_deci_mps = APP_RefereeCan_ReadLe16(&frame->data[4]); referee_can_monitor.barrel_mask = frame->data[6] & 0x1FU; referee_can_monitor.heat_level = frame->data[7]; valid = 1U; } break;
    case APP_REFEREE_CAN_CONTROL_ACK_ID: if (frame->dlc == 8U) { referee_can_monitor.control_ack_command = frame->data[0]; referee_can_monitor.control_ack_parameter = frame->data[1]; referee_can_monitor.control_ack_received = 1U; if (referee_gun_heat_sync.pending != 0U && frame->data[0] == APP_REFEREE_CAN_GUN_HEAT_COMMAND && frame->data[1] == referee_gun_heat_sync.heat) { referee_gun_heat_sync.pending = 0U; referee_can_monitor.heat_level = referee_gun_heat_sync.heat; } valid = 1U; } break;
    default: break;
  }
  if (valid == 0U) referee_can_monitor.invalid_frame_count++; else { referee_can_monitor.received_frame_count++; referee_can_monitor.last_rx_tick = rx_tick; referee_can_monitor.gun_online = 1U; }
  if (frame->standard_id == APP_REFEREE_CAN_BOOT_ID && frame->dlc == 0U)
    referee_gun_led_pending = 1U;
  if (frame->standard_id == APP_REFEREE_CAN_CONTROL_ACK_ID && frame->dlc == 8U)
  {
    uint8_t expected[8] = {0};
    expected[0] = referee_gun_network_profile == 0U ? 0x00U :
                  (referee_gun_network_profile == 1U ? 0x1FU : 0x10U);
    if (memcmp(expected, frame->data, sizeof(expected)) == 0) referee_gun_led_pending = 0U;
  }
}

void APP_RefereeCan_Init(void)
{
  referee_can_monitor = (APP_RefereeCanMonitor_t){0}; referee_armor_id_query = (APP_ArmorIdQuery_t){0}; referee_armor_threshold_request = (APP_ArmorThresholdRequest_t){0}; referee_armor_threshold_sequence = 0U; referee_startup_threshold_active = 1U; memset(referee_startup_threshold_done, 0, sizeof(referee_startup_threshold_done)); referee_startup_threshold_pending = 0U; referee_startup_threshold_node = 0U; referee_startup_threshold_sequence = 0U; referee_startup_threshold_attempts = 0U; referee_startup_threshold_next_ms = 0U; referee_gun_heat_sync = (APP_GunHeatSync_t){0}; referee_maintenance_silent = 0U; referee_elapsed_ms = 0U; referee_next_gun_query_ms = APP_REFEREE_CAN_GUN_QUERY_FIRST_MS; referee_last_armor_query_ms = 0U; referee_armor_query_node = 1U;
  (void)BSP_Can_Init(); (void)BSP_Time_Register1msCallback(APP_RefereeCan_Tick1ms); APP_ArmorEnum_Init(0U);
}

void APP_RefereeCan_Task(void)
{
  BSP_CanFrame_t frame; uint32_t now;
  BSP_Can_Task();
  now = referee_elapsed_ms;
  while (BSP_Can_Read(&frame) != 0U) APP_RefereeCan_HandleFrame(&frame, now);
  if (referee_maintenance_silent != 0U) return;
  APP_ArmorEnum_Task(now); APP_RefereeCan_SyncArmorNodes();
  APP_RefereeCan_UpdateOnlineState(now);
  if (referee_armor_id_query.status == APP_ARMOR_ID_QUERY_PENDING &&
      (int32_t)(now - referee_armor_id_query.deadline_ms) >= 0)
  {
    referee_armor_id_query.status = APP_ARMOR_ID_QUERY_TIMEOUT;
  }
  if (referee_armor_threshold_request.status == APP_ARMOR_THRESHOLD_PENDING &&
      (int32_t)(now - referee_armor_threshold_request.deadline_ms) >= 0)
  {
    referee_armor_threshold_request.status = APP_ARMOR_THRESHOLD_TIMEOUT;
  }
  if (APP_RefereeCan_ProcessStartupArmorThreshold(now) != 0U)
  {
    return;
  }
  if ((int32_t)(now - referee_next_gun_query_ms) >= 0)
  {
    referee_next_gun_query_ms += APP_REFEREE_CAN_GUN_QUERY_PERIOD_MS;
    if (BSP_Can_Send(APP_REFEREE_CAN_GUN_QUERY_ID, NULL, 0U) != 0U) { referee_can_monitor.query_tx_count++; referee_can_monitor.gun_query_tx_count++; } else { referee_can_monitor.query_tx_error_count++; referee_can_monitor.gun_query_tx_error_count++; }
  }
  if (APP_ArmorEnum_ActiveNodeCount() != 0U && (uint32_t)(now - referee_last_armor_query_ms) >= APP_REFEREE_CAN_ARMOR_QUERY_PERIOD_MS)
  {
    uint16_t id;
    for (uint8_t searched = 0U; searched < APP_ARMOR_ENUM_NODE_COUNT; searched++)
    {
      if (APP_ArmorEnum_IsNodeAssigned(referee_armor_query_node)) break;
      referee_armor_query_node = (uint8_t)(referee_armor_query_node % APP_ARMOR_ENUM_NODE_COUNT + 1U);
    }
    referee_last_armor_query_ms = now; id = APP_ArmorEnum_BusinessId(referee_armor_query_node, APP_ARMOR_OFFSET_STATUS_QUERY);
    if (BSP_Can_Send(id, NULL, 0U) != 0U) { referee_can_monitor.query_tx_count++; referee_can_monitor.armor_query_tx_count++; } else { referee_can_monitor.query_tx_error_count++; referee_can_monitor.armor_query_tx_error_count++; }
    referee_armor_query_node++; if (referee_armor_query_node > APP_ARMOR_ENUM_NODE_COUNT) referee_armor_query_node = 1U;
  }
  APP_RefereeCan_ProcessGunHeatSync(now);
  APP_RefereeCan_ProcessGunLed(now);
}

uint8_t APP_RefereeCan_IsMaintenanceSilent(void)
{
  return referee_maintenance_silent;
}

void APP_RefereeCan_RequestGunHeat(uint8_t heat)
{
  referee_gun_led_pending = 1U;
  referee_gun_heat_sync.pending = 1U;
  referee_gun_heat_sync.heat = heat;
  referee_gun_heat_sync.attempts = 0U;
  referee_gun_heat_sync.next_attempt_ms = referee_elapsed_ms;
}

APP_ArmorIdQueryStatus_t APP_RefereeCan_RequestArmorIdentity(uint8_t node_id)
{
  uint16_t id;
  if (node_id == 0U || node_id > APP_ARMOR_ENUM_NODE_COUNT)
  {
    referee_armor_id_query.status = APP_ARMOR_ID_QUERY_INVALID_NODE;
    return referee_armor_id_query.status;
  }
  if (APP_ArmorEnum_IsReady() == 0U)
  {
    referee_armor_id_query.status = APP_ARMOR_ID_QUERY_ENUM_NOT_READY;
    return referee_armor_id_query.status;
  }
  if (!APP_ArmorEnum_IsNodeAssigned(node_id))
  {
    referee_armor_id_query.status = APP_ARMOR_ID_QUERY_INVALID_NODE;
    return referee_armor_id_query.status;
  }
  if (referee_armor_id_query.status == APP_ARMOR_ID_QUERY_PENDING)
  {
    return APP_ARMOR_ID_QUERY_BUSY;
  }

  referee_armor_id_query = (APP_ArmorIdQuery_t){0};
  referee_armor_id_query.requested_node_id = node_id;
  id = APP_ArmorEnum_BusinessId(node_id, APP_ARMOR_OFFSET_NODE_ID_QUERY);
  if (id == 0U || BSP_Can_Send(id, NULL, 0U) == 0U)
  {
    referee_armor_id_query.status = APP_ARMOR_ID_QUERY_TX_FAILED;
    return referee_armor_id_query.status;
  }
  referee_armor_id_query.status = APP_ARMOR_ID_QUERY_PENDING;
  referee_armor_id_query.deadline_ms = referee_elapsed_ms + APP_ARMOR_ID_QUERY_TIMEOUT_MS;
  return referee_armor_id_query.status;
}

void APP_RefereeCan_GetArmorIdentityQuery(APP_ArmorIdQuery_t *query)
{
  if (query != NULL) { *query = referee_armor_id_query; }
}

APP_ArmorThresholdStatus_t APP_RefereeCan_RequestArmorHitThreshold(uint8_t node_id, uint32_t threshold)
{
  /* Runtime CLI writes remain disabled.  The startup-only default write is
     handled separately after automatic enumeration completes. */
  (void)node_id;
  (void)threshold;
  referee_armor_threshold_request.status = APP_ARMOR_THRESHOLD_REJECTED;
  return referee_armor_threshold_request.status;
}

void APP_RefereeCan_GetArmorThresholdRequest(APP_ArmorThresholdRequest_t *request)
{
  if (request != NULL) { *request = referee_armor_threshold_request; }
}

void APP_RefereeCan_ClearArmorThresholdRequest(void)
{
  if (referee_armor_threshold_request.status != APP_ARMOR_THRESHOLD_PENDING)
  {
    referee_armor_threshold_request.status = APP_ARMOR_THRESHOLD_IDLE;
  }
}
