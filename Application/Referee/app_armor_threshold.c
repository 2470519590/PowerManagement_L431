#include "app_armor_threshold.h"
#include "app_armor_threshold_store.h"
#include "app_referee_can.h"
#include <string.h>

#define MOTION_TIMEOUT_MS 1000U
#define ACK_TIMEOUT_MS 100U
#define RETRY_BACKOFF_MS 1000U
#define APPLY_REFRESH_MS 2000U
#define MAX_ATTEMPTS 3U

APP_ArmorThresholdMonitor_t armor_threshold_monitor;
static uint32_t motion_tick, next_tx, pending_value;
static uint8_t pending_node, sequence, attempts, cursor;
static uint8_t known_uid[4][APP_ARMOR_ENUM_UID_BYTES];
static uint32_t retry_due[4];
static uint32_t refresh_due[4];

static uint32_t Desired(uint8_t slot)
{
  return armor_threshold_monitor.values[slot][armor_threshold_monitor.motion == APP_MOTION_STILL ? 0 : 1];
}

void APP_ArmorThreshold_Init(void)
{
  memset(&armor_threshold_monitor, 0, sizeof(armor_threshold_monitor));
  memset(known_uid, 0, sizeof(known_uid));
  memset(retry_due, 0, sizeof(retry_due));
  memset(refresh_due, 0, sizeof(refresh_due));
  for (uint8_t i = 0; i < 4; i++)
  {
    armor_threshold_monitor.values[i][0] = APP_ARMOR_THRESHOLD_DEFAULT_LOW;
    armor_threshold_monitor.values[i][1] = APP_ARMOR_THRESHOLD_DEFAULT_HIGH;
  }
  armor_threshold_monitor.storage_status = APP_ArmorThresholdStore_Load(armor_threshold_monitor.values);
  motion_tick = next_tx = pending_value = 0U;
  pending_node = sequence = attempts = cursor = 0U;
}

uint8_t APP_ArmorThreshold_Configure(uint8_t node, uint8_t profile, uint32_t value)
{
  uint32_t values[4][2];
  if (node == 0U || node > 4U || profile > 1U ||
      value < APP_ARMOR_HIT_THRESHOLD_MIN || value > APP_ARMOR_HIT_THRESHOLD_MAX) return 1U;
  memcpy(values, armor_threshold_monitor.values, sizeof(values));
  values[node - 1U][profile] = value;
  if (values[node - 1U][0] > values[node - 1U][1]) return 1U;
  if (memcmp(values, armor_threshold_monitor.values, sizeof(values)) == 0 &&
      armor_threshold_monitor.storage_status == 1U) return 0U;
  if (!APP_ArmorThresholdStore_Save(values))
  {
    armor_threshold_monitor.storage_status = 2U;
    return 2U;
  }
  memcpy(armor_threshold_monitor.values, values, sizeof(values));
  armor_threshold_monitor.storage_status = 1U;
  retry_due[node - 1U] = 0U;
  armor_threshold_monitor.failed_mask &= (uint8_t)~(1U << (node - 1U));
  return 0U;
}

uint8_t APP_ArmorThreshold_SetMotion(uint8_t motion, uint32_t now)
{
  if (motion > APP_MOTION_MOVING) return 0U;
  if (motion != armor_threshold_monitor.motion)
  {
    memset(retry_due, 0, sizeof(retry_due));
    memset(refresh_due, 0, sizeof(refresh_due));
    armor_threshold_monitor.failed_mask = 0U;
  }
  armor_threshold_monitor.motion = (APP_MotionState_t)motion;
  motion_tick = now;
  return 1U;
}

void APP_ArmorThreshold_Invalidate(uint8_t node)
{
  if (node == 0U || node > 4U) return;
  armor_threshold_monitor.applied[node - 1U] = 0U;
  armor_threshold_monitor.applied_mask &= (uint8_t)~(1U << (node - 1U));
  armor_threshold_monitor.failed_mask &= (uint8_t)~(1U << (node - 1U));
  retry_due[node - 1U] = 0U;
  refresh_due[node - 1U] = 0U;
  if (pending_node == node) pending_node = 0U;
}

void APP_ArmorThreshold_OnAck(uint8_t node, const uint8_t data[8])
{
  if (node != pending_node || !node || data[0] != APP_ARMOR_PARAM_P04_THR_HIT ||
      data[6] != sequence || data[7] != 0U) return;
  uint32_t value = (uint32_t)data[2] | ((uint32_t)data[3] << 8) |
                   ((uint32_t)data[4] << 16) | ((uint32_t)data[5] << 24);
  if (data[1] != 0U || value != pending_value) return;
  armor_threshold_monitor.applied[node - 1U] = value;
  armor_threshold_monitor.failed_mask &= (uint8_t)~(1U << (node - 1U));
  refresh_due[node - 1U] = 0U;
  pending_node = 0U;
}

void APP_ArmorThreshold_Task(uint32_t now)
{
  if ((uint32_t)(now - motion_tick) >= MOTION_TIMEOUT_MS)
    (void)APP_ArmorThreshold_SetMotion(APP_MOTION_UNKNOWN, now);
  armor_threshold_monitor.applied_mask = 0U;
  for (uint8_t i = 0; i < 4; i++)
  {
    if (!APP_ArmorEnum_IsNodeAssigned(i + 1U))
    {
      APP_ArmorThreshold_Invalidate(i + 1U);
      continue;
    }
    if (memcmp(known_uid[i], armor_enum_diag.nodes[i].uid, sizeof(known_uid[i])) != 0)
    {
      memcpy(known_uid[i], armor_enum_diag.nodes[i].uid, sizeof(known_uid[i]));
      APP_ArmorThreshold_Invalidate(i + 1U);
    }
    if (armor_threshold_monitor.applied[i] == Desired(i))
    {
      if (refresh_due[i] == 0U) refresh_due[i] = now + APPLY_REFRESH_MS;
      else if ((int32_t)(now - refresh_due[i]) >= 0)
      {
        /* Runtime P04 is volatile on the armor board. A low-rate refresh
           repairs a silent reset without flooding the CAN bus. */
        armor_threshold_monitor.applied[i] = 0U;
        armor_threshold_monitor.applied_mask &= (uint8_t)~(1U << i);
        refresh_due[i] = now + APPLY_REFRESH_MS;
      }
    }
    if (armor_threshold_monitor.applied[i] == Desired(i)) armor_threshold_monitor.applied_mask |= (uint8_t)(1U << i);
  }
  if (pending_node && Desired(pending_node - 1U) != pending_value) pending_node = 0U;
  if (pending_node)
  {
    if ((int32_t)(now - next_tx) < 0) return;
    if (attempts >= MAX_ATTEMPTS)
    {
      armor_threshold_monitor.failed_mask |= (uint8_t)(1U << (pending_node - 1U));
      retry_due[pending_node - 1U] = now + RETRY_BACKOFF_MS;
      pending_node = 0U;
    }
  }
  if (!pending_node)
  {
    for (uint8_t n = 0; n < 4; n++)
    {
      uint8_t slot = cursor++ % 4U;
      if (!APP_ArmorEnum_IsNodeAssigned(slot + 1U) ||
          armor_threshold_monitor.applied[slot] == Desired(slot) ||
          (int32_t)(now - retry_due[slot]) < 0) continue;
      pending_node = slot + 1U;
      pending_value = Desired(slot);
      attempts = 0U;
      sequence++;
      break;
    }
  }
  if (!pending_node) return;
  /* Once any different write is on the wire, the older cached value cannot
     prove the board still has it, even if its ACK is lost during a reversal. */
  armor_threshold_monitor.applied[pending_node - 1U] = 0U;
  armor_threshold_monitor.applied_mask &= (uint8_t)~(1U << (pending_node - 1U));
  uint8_t data[8] = {APP_ARMOR_PARAM_P04_THR_HIT, (uint8_t)pending_value,
    (uint8_t)(pending_value >> 8), (uint8_t)(pending_value >> 16),
    (uint8_t)(pending_value >> 24), 0U, sequence, 0U};
  (void)BSP_Can_Send(APP_ArmorEnum_BusinessId(pending_node, APP_ARMOR_OFFSET_PARAM_SET), data, 8U);
  attempts++;
  next_tx = now + ACK_TIMEOUT_MS;
}
