#include "power_can.h"
#include "app_power.h"
#include "app_power_config.h"
#include "bsp_watchdog.h"
#include "stm32l4xx_hal.h"
#include <string.h>

volatile PowerCanDiagnostics_t power_can_diagnostics;
/* One outstanding write at a time: retain its result even if transmission fails. */
static uint8_t write_cached;
static uint8_t last_write[8];
static BSP_CanFrame_t last_write_reply;
static uint8_t outputs_cached, last_outputs[8];
static BSP_CanFrame_t last_outputs_reply;
static uint8_t mode_configured;
#ifndef POWER_UART_ONLY
static enum { TX_IDLE, TX_BOOT_ANNOUNCE, TX_REPLY } pending_tx;
#endif

static uint32_t Read32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8U) |
         ((uint32_t)p[2] << 16U) | ((uint32_t)p[3] << 24U);
}
static void Put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8U); }
static void Put32(uint8_t *p, uint32_t v) { Put16(p, v); Put16(p + 2, v >> 16U); }

static PowerMonitorState_t Snapshot(void)
{
  PowerMonitorState_t state;
  APP_Power_GetStateSnapshot(&state);
  return state;
}

uint8_t APP_PowerCan_GetRobotState(void) { return power_can_diagnostics.robot_state; }

static void Status(const PowerMonitorState_t *s, uint8_t data[2])
{
  const PowerChannelState_t *c = &s->channel[POWER_CHANNEL_CHASSIS];
  const PowerChannelState_t *g = &s->channel[POWER_CHANNEL_GIMBAL];
  uint8_t energy = c->power_cut_active ? 2U : (c->power_limit_exceeded ? 1U : 0U);
  data[0] = (uint8_t)((s->adc_fault_active ? 2U : 1U) |
      ((c->switch_state == POWER_SWITCH_ON) << 2U) |
      ((g->switch_state == POWER_SWITCH_ON) << 3U) |
      (APP_PowerCan_GetRobotState() << 4U) | (energy << 6U));
  data[1] = (uint8_t)((c->overcurrent_active ? 1U : 0U) |
                     (g->overcurrent_active ? 2U : 0U));
}

void APP_PowerCan_GetStatus(uint8_t data[2])
{
  PowerMonitorState_t s = Snapshot();
  Status(&s, data);
}

static uint8_t Query(const BSP_CanFrame_t *r)
{
  if (r->dlc == 0U) return 1U;
  if (r->dlc != 8U) return 0U;
  for (unsigned i = 0U; i < 8U; ++i) if (r->data[i]) return 0U;
  return 1U;
}

static uint32_t Parameter(const PowerChannelState_t *s, uint8_t id)
{
  switch (id) {
    case 1U: return s->power_limit_w;
    case 2U: return s->current_limit_ma;
    case 3U: return s->buffer_deci_j;
    case 4U: return s->switch_state == POWER_SWITCH_ON;
    case 5U: return s->overcurrent_active;
    case 6U: return s->power_control_enabled;
    case 7U: return s->power_limit_mw;
    case 8U: return APP_Power_GetEmergency();
    default: return 0U;
  }
}

static uint8_t Set(uint8_t id, uint8_t ch, uint32_t value)
{
  switch (id) {
    case 1U:
      if (!value || value > (ch ? APP_POWER_APPLICATION_LIMIT_MAX_W : APP_POWER_CHASSIS_LIMIT_MAX_W)) return 1U;
      return (ch ? APP_Power_SetGimbalPowerLimit((uint16_t)value) :
                   APP_Power_SetApplicationPowerLimit((uint16_t)value)) ? 0U : 2U;
    case 2U:
      if (value > APP_POWER_CURRENT_LIMIT_MAX_MA) return 1U;
      return (ch ? APP_Power_SetGimbalCurrentLimit(value) :
                   APP_Power_SetSafetyCurrentLimit(value)) ? 0U : 2U;
    case 3U:
      if (value > 65535U) return 1U;
      return (ch ? APP_Power_SetGimbalBufferEnergy((uint16_t)value) :
                   APP_Power_SetApplicationBufferEnergy((uint16_t)value)) ? 0U : 2U;
    case 4U:
      if (value > 1U) return 1U;
      return APP_Power_SetOutputState((PowerChannel_t)ch,
                 value ? POWER_SWITCH_ON : POWER_SWITCH_OFF) ? 0U : 2U;
    case 5U:
      if (value != 0U) return 1U;
      return APP_Power_ClearChannelOvercurrent((PowerChannel_t)ch) ? 0U : 2U;
    case 6U:
      if (value > 1U) return 1U;
      return APP_Power_SetControlEnabled((PowerChannel_t)ch, (uint8_t)value) ? 0U : 2U;
    case 7U:
      if (ch != 0U || !value || value > APP_POWER_CHASSIS_LIMIT_MAX_W * 1000U) return 1U;
      return APP_Power_SetChassisPowerLimitMilliwatt(value) ? 0U : 2U;
    case 8U:
      if (ch != 0U || value > 1U) return 1U;
      return APP_Power_SetEmergency((uint8_t)value) ? 0U : 2U;
    default: return 1U;
  }
}

uint8_t APP_PowerCan_Handle(const BSP_CanFrame_t *r, BSP_CanFrame_t *reply)
{
  if (r->standard_id < 0x300U || r->standard_id > 0x33FU) return 0U;
  /* Reply/reserved IDs are not requests, including our own looped-back frames. */
  switch (r->standard_id) {
    case POWER_CAN_PING: case POWER_CAN_FAULT_QUERY:
    case POWER_CAN_STATUS_QUERY: case POWER_CAN_CHASSIS_QUERY:
    case POWER_CAN_OTHER_QUERY:
      if (!Query(r)) goto bad;
      break;
    case POWER_CAN_PARAM_READ: case POWER_CAN_PARAM_WRITE:
      if (r->dlc != 8U || r->data[7] != 0U) goto bad;
      break;
    case POWER_CAN_ENERGY_QUERY:
      if (r->dlc != 1U || r->data[0] > 1U) goto bad;
      break;
    case 0x33AU:
      if (r->dlc != 8U || !r->data[0] || (r->data[0] & ~3U) ||
          (r->data[1] & ~r->data[0])) goto bad;
      for (unsigned i = 3U; i < 8U; ++i) if (r->data[i]) goto bad;
      break;
    case POWER_CAN_ROBOT_SET:
      if (r->dlc != 8U) goto bad;
      for (unsigned i = 2U; i < 8U; ++i) if (r->data[i]) goto bad;
      break;
    default: return 0U;
  }
  ++power_can_diagnostics.requests;
  power_can_diagnostics.last_master_tick = HAL_GetTick();
  /* 08是主控显式同步点，包括主控独立重启后同序号的重复08。
   * 不动MOS，只结束旧输出事务；普通输出重传仍保留去重。 */
  if (r->standard_id == POWER_CAN_PARAM_WRITE && r->data[0] == 8U &&
      r->data[1] == 0U && Read32(r->data + 2) <= 1U) {
    outputs_cached = 0U;
    mode_configured = 1U;
  }
  if (r->standard_id == 0x33AU && outputs_cached && !memcmp(r->data, last_outputs, 8U)) {
    *reply = last_outputs_reply;
    /* 去重不重开MOS，但ACK不能把保护动作之前的状态冒充当前状态。 */
    PowerMonitorState_t current = Snapshot();
    reply->data[4] = (current.channel[0].switch_state == POWER_SWITCH_ON ? 1U : 0U) |
                     (current.channel[1].switch_state == POWER_SWITCH_ON ? 2U : 0U);
    return 1U;
  }
  /* 0x09 is a voltage sample, not a persistent parameter transaction. */
  if (r->standard_id == POWER_CAN_PARAM_WRITE && r->data[0] == 9U) {
    uint32_t mv = Read32(r->data + 2);
    *reply = (BSP_CanFrame_t){.standard_id = POWER_CAN_PARAM_ACK, .dlc = 8U};
    reply->data[0] = 9U;
    reply->data[1] = r->data[1];
    reply->data[6] = r->data[6];
    if (r->data[1] || (mv && (mv < 2600U || mv > 28000U))) reply->data[7] = 1U;
    else APP_Power_SetBusVoltage((uint16_t)mv);
    Put32(reply->data + 2, APP_Power_GetBusVoltage());
    return 1U;
  }
  if (r->standard_id == POWER_CAN_PARAM_WRITE && write_cached &&
      memcmp(r->data, last_write, sizeof(last_write)) == 0) {
    *reply = last_write_reply;
    return 1U;
  }
  *reply = (BSP_CanFrame_t){.standard_id = (uint16_t)(r->standard_id + 1U), .dlc = 8U};
  PowerMonitorState_t s = Snapshot();
  uint8_t *d = reply->data;
  if (r->standard_id == 0x33AU) {
    uint8_t ok = APP_Power_SetOutputs(r->data[0], r->data[1]);
    s = Snapshot();
    d[0] = r->data[0]; d[1] = r->data[1]; d[2] = r->data[2];
    d[3] = ok ? 0U : 2U;
    d[4] = (s.channel[0].switch_state == POWER_SWITCH_ON ? 1U : 0U) |
           (s.channel[1].switch_state == POWER_SWITCH_ON ? 2U : 0U);
    memcpy(last_outputs, r->data, 8U); last_outputs_reply = *reply; outputs_cached = 1U;
  } else if (r->standard_id == POWER_CAN_PING) {
    d[0] = 1U; /* protocol major */
    d[1] = 6U; /* 1.6 adds parameter 09; 331 Byte7 retains boot synchronization. */
    d[2] = 3U; /* power node class */
    d[3] = BSP_Watchdog_WasReset() ? 2U : 0U;
    Put32(d + 4, HAL_GetTick());
  } else if (r->standard_id == POWER_CAN_FAULT_QUERY) {
    Status(&s, d);
    d[0] = d[1]; d[1] = s.adc_fault_active;
    d[2] = (uint8_t)s.channel[0].last_fault; d[3] = (uint8_t)s.channel[1].last_fault;
    d[4] = BSP_Watchdog_WasReset() ? 2U : 0U;
#ifndef POWER_UART_ONLY
    d[5] = BSP_Can_GetHealth();
    Put16(d + 6, bsp_can_diagnostics.rx_drop_count);
#endif
  } else if (r->standard_id == POWER_CAN_STATUS_QUERY) {
    Status(&s, d);
#ifndef POWER_UART_ONLY
    d[2] = BSP_Can_GetHealth();
#endif
    d[3] = BSP_Watchdog_WasReset() ? 2U : 0U;
    d[4] = (s.channel[0].power_control_enabled ? 3U : 0U) |
           (s.channel[1].power_control_enabled ? 12U : 0U);
    d[5] = s.sampling_enabled;
    d[6] = APP_Power_GetEmergency();
    d[7] = mode_configured;
  } else if (r->standard_id == POWER_CAN_CHASSIS_QUERY || r->standard_id == POWER_CAN_OTHER_QUERY) {
    const PowerChannelState_t *c = &s.channel[r->standard_id == POWER_CAN_CHASSIS_QUERY ? 0U : 1U];
    uint16_t voltage = APP_Power_GetBusVoltage();
    Put16(d, voltage);
    Put16(d + 2, c->current_avg_ma);
    Put32(d + 4, (uint32_t)((uint64_t)c->current_avg_ma * voltage / 1000U));
  } else if (r->standard_id == POWER_CAN_ENERGY_QUERY) {
    const PowerChannelState_t *c = &s.channel[r->data[0]];
    d[0] = r->data[0];
    d[1] = (c->power_limit_exceeded ? 1U : 0U) | (c->power_cut_active ? 2U : 0U) |
           (c->power_control_enabled ? 12U : 0U);
    Put16(d + 2, c->power_limit_w);
    Put16(d + 4, c->buffer_max_deci_j);
    Put16(d + 6, c->buffer_deci_j);
  } else if (r->standard_id == POWER_CAN_ROBOT_SET) {
    d[0] = r->data[0]; d[1] = r->data[1];
    d[2] = r->data[0] > 2U ? 1U : 0U;
    if (d[2] == 0U) power_can_diagnostics.robot_state = r->data[0];
    d[3] = APP_PowerCan_GetRobotState();
  } else {
    uint8_t id = r->data[0], ch = r->data[1];
    d[0] = id; d[1] = ch; d[6] = r->data[6];
    if (id < 1U || id > 8U || ch > 1U || (id==8U && ch!=0U)) d[7] = 1U;
    else {
      if (r->standard_id == POWER_CAN_PARAM_WRITE) d[7] = Set(id, ch, Read32(r->data + 2));
      else if (Read32(r->data + 2) != 0U) d[7] = 1U;
      s = Snapshot(); /* Read back actual state after a setter, not an old report. */
      Put32(d + 2, Parameter(&s.channel[ch], id));
    }
  }
  if (r->standard_id == POWER_CAN_PARAM_WRITE) {
    memcpy(last_write, r->data, sizeof(last_write));
    last_write_reply = *reply;
    write_cached = 1U;
  }
  return 1U;
bad:
  ++power_can_diagnostics.bad_format;
  return 0U;
}

void APP_PowerProtocol_Init(void)
{
  power_can_diagnostics = (PowerCanDiagnostics_t){0};
  write_cached = 0U;
  outputs_cached = 0U;
  mode_configured = 0U;
#ifndef POWER_UART_ONLY
  pending_tx = TX_IDLE;
#endif
}

#ifndef POWER_UART_ONLY
void APP_PowerCan_Init(void)
{
  APP_PowerProtocol_Init();
  power_can_diagnostics.can_ready = BSP_Can_Init();
  /* 启动通告只提交一次，发送结果留在 BSP 统计，不计入业务回复。 */
  if (power_can_diagnostics.can_ready && BSP_Can_SendStart(POWER_CAN_BOOT_ANNOUNCE, NULL, 0U)) {
    pending_tx = TX_BOOT_ANNOUNCE;
  }
}

void APP_PowerCan_Task(void)
{
  BSP_CanFrame_t r, reply;
  BSP_Can_Task();
  power_can_diagnostics.can_ready = bsp_can_diagnostics.ready;
  if (pending_tx != TX_IDLE) {
    uint8_t result=BSP_Can_SendPoll();
    if(result==BSP_CAN_TX_PENDING)return;
    if (pending_tx == TX_REPLY) {
      if(result==BSP_CAN_TX_OK)++power_can_diagnostics.replies;
      else ++power_can_diagnostics.tx_failed;
    }
    pending_tx = TX_IDLE;
  }
  if (BSP_Can_Read(&r) && APP_PowerCan_Handle(&r, &reply)) {
    if (BSP_Can_SendStart(reply.standard_id, reply.data, reply.dlc)) pending_tx = TX_REPLY;
    else ++power_can_diagnostics.tx_failed;
  }
}
#endif
