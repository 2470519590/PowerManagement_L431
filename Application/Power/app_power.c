#include "app_power.h"
#include "app_power_config.h"
#include "bsp_adc.h"
#include "bsp_power.h"
#include "bsp_time.h"
#include "bsp_critical.h"
#include "bsp_ina180.h"
#include <stddef.h>

volatile PowerMonitorState_t power_monitor;
volatile PowerDebugChannel_t power_debug[POWER_CHANNEL_COUNT];

typedef struct
{
  uint64_t sum_w;
  uint64_t sum_ma;
  uint32_t peak_w;
  uint32_t samples;
  uint32_t cut_remaining_ms;
  uint32_t overcurrent_elapsed_ms;
  uint8_t saturation_risk;
  int32_t energy_remainder;
} PowerChannelRuntime_t;

static PowerChannelRuntime_t power_runtime[POWER_CHANNEL_COUNT];
static uint32_t power_sample_elapsed_ms;
static uint32_t power_settlement_elapsed_ms;
static uint8_t power_settlement_due;
static uint8_t power_sample_mask;
static volatile uint16_t bus_voltage_mv = APP_POWER_BUS_VOLTAGE_MV;
static uint16_t bus_voltage_remaining_ms;

void APP_Power_SetBusVoltage(uint16_t millivolts)
{
  uint32_t mask = BSP_Critical_Enter();
  bus_voltage_mv = millivolts ? millivolts : APP_POWER_BUS_VOLTAGE_MV;
  bus_voltage_remaining_ms = millivolts ? 1000U : 0U;
  BSP_Critical_Exit(mask);
}

uint16_t APP_Power_GetBusVoltage(void) { return bus_voltage_mv; }
static uint8_t power_pair_started;
static uint8_t power_report_valid;
static uint32_t power_report_sequence;
static PowerReportSnapshot_t power_report_snapshot;
static uint8_t emergency_mode;

static void APP_Power_Tick1ms(void);
static void APP_Power_OnSample(BSP_AdcChannel_t channel, uint16_t raw);

static void APP_Power_SetState(PowerChannel_t channel, PowerSwitchState_t state)
{
  if (channel == POWER_CHANNEL_CHASSIS)
  {
    BSP_Power_ChassisSet(state == POWER_SWITCH_ON);
  }
  else
  {
    BSP_Power_OtherSet(state == POWER_SWITCH_ON);
  }
  power_monitor.channel[channel].switch_state = state;
}

static uint8_t APP_Power_CanTurnOn(PowerChannel_t channel)
{
  const volatile PowerChannelState_t *state = &power_monitor.channel[channel];
  return emergency_mode || (power_monitor.sampling_enabled && !power_monitor.adc_fault_active &&
         !state->power_cut_active && !state->overcurrent_active);
}

uint8_t APP_Power_SetOutputState(PowerChannel_t channel, PowerSwitchState_t state)
{
  uint32_t primask;
  if ((uint32_t)channel >= POWER_CHANNEL_COUNT) return 0U;
  if (state != POWER_SWITCH_ON && state != POWER_SWITCH_OFF) return 0U;
  /* Protection validation and MOS write must not be interrupted by a trip. */
  primask = BSP_Critical_Enter();
  if (state == POWER_SWITCH_ON && !APP_Power_CanTurnOn(channel))
  {
    BSP_Critical_Exit(primask);
    return 0U;
  }
  power_monitor.channel[channel].requested_state = state;
  APP_Power_SetState(channel, state);
  BSP_Critical_Exit(primask);
  return 1U;
}

uint8_t APP_Power_SetOutputs(uint8_t mask, uint8_t values)
{
  uint32_t primask = BSP_Critical_Enter();
  uint8_t accepted = 1U;
  /* 关断始终执行；一路无法开启不阻止另一路完成，也不清除原保护。 */
  for (uint8_t i = 0U; i < POWER_CHANNEL_COUNT; ++i) {
    if (!(mask & (1U << i))) continue;
    if (!APP_Power_SetOutputState((PowerChannel_t)i,
          (values & (1U << i)) ? POWER_SWITCH_ON : POWER_SWITCH_OFF)) accepted = 0U;
  }
  BSP_Critical_Exit(primask);
  return accepted;
}

static void APP_Power_AdcFault(void)
{
  power_monitor.adc_fault_active = 1U;
  power_monitor.sampling_enabled = 0U;
  for (uint8_t i = 0U; i < POWER_CHANNEL_COUNT; i++)
  {
    power_monitor.channel[i].last_fault = POWER_FAULT_ADC;
    if (!emergency_mode) APP_Power_SetState((PowerChannel_t)i, POWER_SWITCH_OFF);
  }
}

static uint8_t APP_Power_ClearOvercurrent(PowerChannel_t channel)
{
  volatile PowerChannelState_t *state = &power_monitor.channel[channel];
  if (!power_monitor.sampling_enabled || power_monitor.adc_fault_active ||
      !power_monitor.adc_success_count || power_monitor.adc_consecutive_failure_count ||
      (state->current_limit_ma && state->current_ma >= state->current_limit_ma)) return 0U;
  state->overcurrent_active = 0U;
  power_runtime[channel].overcurrent_elapsed_ms = 0U;
  return 1U;
}

void APP_Power_Process(void)
{
  for (uint8_t i = 0U; i < POWER_CHANNEL_COUNT; i++)
  {
    PowerDebugCommand_t command = power_debug[i].command;
    if (command != POWER_DEBUG_NONE)
    {
      uint32_t primask = BSP_Critical_Enter();
      power_debug[i].command = POWER_DEBUG_NONE;
      power_debug[i].accepted = 0U;
      switch (command)
      {
        case POWER_DEBUG_OFF:
          power_debug[i].accepted = APP_Power_SetOutputState((PowerChannel_t)i, POWER_SWITCH_OFF);
          break;
        case POWER_DEBUG_ON:
          power_debug[i].accepted = APP_Power_SetOutputState((PowerChannel_t)i, POWER_SWITCH_ON);
          break;
        case POWER_DEBUG_CLEAR_OVERCURRENT:
          power_debug[i].accepted = APP_Power_ClearOvercurrent((PowerChannel_t)i);
          break;
        default:
          break;
      }
      power_debug[i].sequence++;
      BSP_Critical_Exit(primask);
    }
  }
}

void APP_Power_Init(uint8_t watchdog_reset_detected)
{
  uint32_t primask = BSP_Critical_Enter();
  BSP_Power_Init();
  emergency_mode = 0U;
  power_monitor = (PowerMonitorState_t){0};
  for (uint8_t i = 0U; i < POWER_CHANNEL_COUNT; i++)
  {
    power_runtime[i] = (PowerChannelRuntime_t){0};
    power_debug[i] = (PowerDebugChannel_t){0};
    power_monitor.channel[i].requested_state = POWER_SWITCH_OFF;
    volatile PowerChannelState_t *s = &power_monitor.channel[i];
    s->current_limit_ma = i == POWER_CHANNEL_CHASSIS ? APP_POWER_CURRENT_LIMIT_MA : APP_POWER_OTHER_CURRENT_LIMIT_MA;
    if (i == POWER_CHANNEL_CHASSIS) {
      s->power_limit_w = APP_POWER_LIMIT_W;
      s->power_limit_mw = APP_POWER_LIMIT_W * 1000U;
      s->buffer_max_mj = s->power_limit_mw * APP_POWER_BUFFER_SECONDS;
      s->buffer_mj = s->buffer_max_mj;
      s->buffer_max_deci_j = (uint16_t)(s->buffer_max_mj / 100U);
      s->buffer_deci_j = s->buffer_max_deci_j;
      s->power_control_enabled = APP_POWER_LIMIT_ENABLE && APP_POWER_BUFFER_ENABLE;
    }
    APP_Power_SetState((PowerChannel_t)i, POWER_SWITCH_OFF);
  }
  power_sample_elapsed_ms = 0U;
  power_settlement_elapsed_ms = 0U;
  power_settlement_due = 0U;
  power_sample_mask = 0U;
  power_pair_started = 0U;
  power_report_valid = 0U;
  power_report_sequence = 0U;
  power_report_snapshot = (PowerReportSnapshot_t){0};
  BSP_Critical_Exit(primask);
  BSP_Adc_RegisterSampleCallback(APP_Power_OnSample);
  if (!BSP_Adc_Calibrate() || !BSP_Time_Register1msCallback(APP_Power_Tick1ms))
  {
    primask = BSP_Critical_Enter();
    APP_Power_AdcFault();
    BSP_Critical_Exit(primask);
    return;
  }
  primask = BSP_Critical_Enter();
  power_monitor.sampling_enabled = 1U;
  for (uint8_t i = 0U; i < POWER_CHANNEL_COUNT; i++)
  {
    if (!watchdog_reset_detected)
    {
      power_monitor.channel[i].requested_state = POWER_SWITCH_ON;
      APP_Power_SetState((PowerChannel_t)i, POWER_SWITCH_ON);
    }
    else power_monitor.channel[i].last_fault = POWER_FAULT_WATCHDOG;
  }
  BSP_Critical_Exit(primask);
}

static void APP_Power_Tick1ms(void)
{
  uint32_t primask = BSP_Critical_Enter();
  if (bus_voltage_remaining_ms && --bus_voltage_remaining_ms == 0U)
    bus_voltage_mv = APP_POWER_BUS_VOLTAGE_MV;
  for (uint8_t i = 0U; i < POWER_CHANNEL_COUNT; i++)
  {
    PowerChannelRuntime_t *runtime = &power_runtime[i];
    if (runtime->cut_remaining_ms && --runtime->cut_remaining_ms == 0U)
    {
      power_monitor.channel[i].power_cut_active = 0U;
      power_monitor.channel[i].buffer_mj = power_monitor.channel[i].buffer_max_mj / 4U;
      power_monitor.channel[i].buffer_deci_j = (uint16_t)(power_monitor.channel[i].buffer_mj / 100U);
      runtime->energy_remainder = 0;
      if (power_monitor.channel[i].requested_state == POWER_SWITCH_ON &&
          APP_Power_CanTurnOn((PowerChannel_t)i)) APP_Power_SetState((PowerChannel_t)i, POWER_SWITCH_ON);
    }
  }
  if (!power_monitor.sampling_enabled)
  {
    BSP_Critical_Exit(primask);
    return;
  }
  if (++power_settlement_elapsed_ms >= APP_POWER_SETTLEMENT_PERIOD_MS)
  {
    power_settlement_elapsed_ms = 0U;
    power_settlement_due = 1U;
  }
  if (++power_sample_elapsed_ms >= APP_POWER_ADC_SAMPLE_PERIOD_MS)
  {
    uint8_t complete = !power_pair_started || power_sample_mask == 3U;
    BSP_AdcStatus_t status;
    power_sample_elapsed_ms = 0U;
    power_monitor.adc_start_count++;
    status = BSP_Adc_StartPair();
    if (status == BSP_ADC_STATUS_OK && complete) power_monitor.adc_consecutive_failure_count = 0U;
    else
    {
      power_monitor.adc_consecutive_failure_count++;
      /* Missing samples break continuous overcurrent timing. */
      for (uint8_t i = 0U; i < POWER_CHANNEL_COUNT; i++) power_runtime[i].overcurrent_elapsed_ms = 0U;
      if (power_monitor.adc_consecutive_failure_count >= APP_POWER_ADC_MAX_CONSECUTIVE_FAILURES) APP_Power_AdcFault();
    }
    if (status == BSP_ADC_STATUS_OK)
    {
      power_pair_started = 1U;
      power_sample_mask = 0U;
    }
  }
  BSP_Critical_Exit(primask);
}

static void APP_Power_Settle(PowerChannel_t channel)
{
  volatile PowerChannelState_t *state = &power_monitor.channel[channel];
  PowerChannelRuntime_t *runtime = &power_runtime[channel];
  if (!runtime->samples) return;
  state->power_avg_w = (uint32_t)(runtime->sum_w / runtime->samples);
  state->current_avg_ma = (uint32_t)(runtime->sum_ma / runtime->samples);
  state->power_peak_w = runtime->peak_w;
  state->saturation_risk = runtime->saturation_risk;
  runtime->sum_w = 0U;
  runtime->sum_ma = 0U;
  runtime->peak_w = 0U;
  runtime->samples = 0U;
  runtime->saturation_risk = 0U;
  state->power_limit_exceeded = 0U;
  if (!emergency_mode && state->power_control_enabled && !state->power_cut_active)
  {
    uint32_t measured_mw = (uint32_t)((uint64_t)state->current_avg_ma * APP_Power_GetBusVoltage() / 1000U);
    state->power_limit_exceeded = measured_mw > state->power_limit_mw;
    /* PDF 显式公式：E[n]=min(Emax,E[n-1]+0.8*dt*(Plimit-Pactual))。
       mW * ms / 1000 = mJ；保留除法余数，避免小功率差长期丢失。 */
    int64_t numerator = ((int64_t)state->power_limit_mw - measured_mw) *
                        APP_POWER_SETTLEMENT_PERIOD_MS * 8 + runtime->energy_remainder;
    int64_t energy = (int64_t)state->buffer_mj + numerator / 10000;
    runtime->energy_remainder = (int32_t)(numerator % 10000);
    if (energy <= 0) { state->buffer_mj = 0U; runtime->energy_remainder = 0; }
    else if (energy >= state->buffer_max_mj) {
      state->buffer_mj = state->buffer_max_mj; runtime->energy_remainder = 0;
    } else state->buffer_mj = (uint32_t)energy;
    state->buffer_deci_j = (uint16_t)(state->buffer_mj / 100U);
    if (!state->buffer_mj && state->power_limit_exceeded && state->switch_state == POWER_SWITCH_ON) {
      state->power_cut_active = 1U;
      state->power_cut_count++;
      state->last_fault = POWER_FAULT_POWER_CUT;
      runtime->cut_remaining_ms = APP_POWER_CUT_DURATION_MS;
      APP_Power_SetState(channel, POWER_SWITCH_OFF);
      APP_Power_OverLimitCallback();
    }
  }
}

/* Legacy field names are confined to the wire-protocol adapter. */
static void APP_Power_PublishReport(void)
{
  const volatile PowerChannelState_t *chassis = &power_monitor.channel[0];
  const volatile PowerChannelState_t *gimbal = &power_monitor.channel[1];
  power_report_snapshot = (PowerReportSnapshot_t){
    .chassis_power_avg_w = chassis->power_avg_w,
    .chassis_power_peak_w = chassis->power_peak_w,
    .chassis_current_avg_ma = chassis->current_avg_ma,
    .gimbal_current_avg_ma = gimbal->current_avg_ma,
    .gimbal_power_avg_w = gimbal->power_avg_w,
    .gimbal_power_peak_w = gimbal->power_peak_w,
    .gimbal_power_limit_w = gimbal->power_limit_w,
    .gimbal_buffer_deci_j = gimbal->buffer_deci_j,
    .gimbal_power_cut_active = gimbal->power_cut_active,
    .gimbal_power_limit_exceeded = gimbal->power_limit_exceeded,
    .gimbal_adc_fault_active = power_monitor.adc_fault_active,
    .gimbal_fire_prohibited = gimbal->switch_state == POWER_SWITCH_OFF,
    .power_limit_exceeded = chassis->power_limit_exceeded,
    .measurement_saturation_risk = chassis->saturation_risk,
    .power_buffer_deci_j = chassis->buffer_deci_j,
    .power_limit_w = chassis->power_limit_w,
    .current_limit_ma = chassis->current_limit_ma,
    .gimbal_current_limit_ma = gimbal->current_limit_ma,
    .power_cut_active = chassis->power_cut_active,
    .current_overload_active = chassis->overcurrent_active,
    .gimbal_current_overload_active = gimbal->overcurrent_active,
    .adc_fault_active = power_monitor.adc_fault_active,
    .fire_prohibited = chassis->switch_state == POWER_SWITCH_OFF,
    .switch_chassis = chassis->switch_state,
    .switch_reserved = gimbal->switch_state
  };
  power_report_sequence++;
  power_report_valid = 1U;
}

static void APP_Power_OnSample(BSP_AdcChannel_t adc_channel, uint16_t raw)
{
  PowerChannel_t channel = (PowerChannel_t)adc_channel;
  volatile PowerChannelState_t *state;
  PowerChannelRuntime_t *runtime;
  uint32_t primask;
  uint8_t bit;
  if ((uint32_t)channel >= POWER_CHANNEL_COUNT) return;
  primask = BSP_Critical_Enter();
  bit = (uint8_t)(1U << (uint8_t)channel);
  if (!power_monitor.sampling_enabled || !power_pair_started || (power_sample_mask & bit))
  {
    BSP_Critical_Exit(primask);
    return;
  }
  power_sample_mask |= bit;
  state = &power_monitor.channel[channel];
  runtime = &power_runtime[channel];
  state->adc_raw = raw;
  state->current_ma = BSP_INA180_AdcRawToMilliamp(raw, APP_POWER_ADC_REFERENCE_MV);
  state->power_w = BSP_INA180_CurrentMilliampToWatt(state->current_ma, APP_Power_GetBusVoltage());
  if (!emergency_mode && state->current_limit_ma && state->current_ma >= state->current_limit_ma && !state->overcurrent_active)
  {
    runtime->overcurrent_elapsed_ms += APP_POWER_ADC_SAMPLE_PERIOD_MS;
    if (runtime->overcurrent_elapsed_ms >= APP_POWER_OVERCURRENT_DURATION_MS)
    {
      state->overcurrent_active = 1U;
      state->overcurrent_count++;
      state->last_fault = POWER_FAULT_OVERCURRENT;
      state->requested_state = POWER_SWITCH_OFF;
      APP_Power_SetState(channel, POWER_SWITCH_OFF);
    }
  }
  else if (!state->overcurrent_active) runtime->overcurrent_elapsed_ms = 0U;
  runtime->sum_w += state->power_w;
  runtime->sum_ma += state->current_ma;
  if (state->power_w > runtime->peak_w) runtime->peak_w = state->power_w;
  if (state->power_w > APP_POWER_MEASUREMENT_WARNING_W) runtime->saturation_risk = 1U;
  runtime->samples++;
  if (power_sample_mask == 3U)
  {
    power_monitor.adc_success_count++;
    if (power_settlement_due)
    {
      power_settlement_due = 0U;
      for (uint8_t i = 0U; i < POWER_CHANNEL_COUNT; i++) APP_Power_Settle((PowerChannel_t)i);
      APP_Power_PublishReport();
    }
  }
  BSP_Critical_Exit(primask);
}

uint8_t APP_Power_GetLatestReportSnapshot(PowerReportSnapshot_t *snapshot, uint32_t *sequence)
{
  uint32_t primask;
  if (!snapshot || !sequence) return 0U;
  primask = BSP_Critical_Enter();
  if (!power_report_valid)
  {
    BSP_Critical_Exit(primask);
    return 0U;
  }
  *snapshot = power_report_snapshot;
  *sequence = power_report_sequence;
  BSP_Critical_Exit(primask);
  return 1U;
}

void APP_Power_GetStateSnapshot(PowerMonitorState_t *snapshot)
{
  uint32_t mask = BSP_Critical_Enter();
  *snapshot = power_monitor;
  BSP_Critical_Exit(mask);
}

void APP_Power_GetRawSnapshot(PowerRawSnapshot_t *snapshot)
{
  uint32_t primask;
  if (!snapshot) return;
  primask = BSP_Critical_Enter();
  *snapshot = (PowerRawSnapshot_t){
    .adc_chassis_raw = power_monitor.channel[0].adc_raw,
    .adc_gimbal_raw = power_monitor.channel[1].adc_raw,
    .chassis_current_ma = power_monitor.channel[0].current_ma,
    .gimbal_current_ma = power_monitor.channel[1].current_ma,
    .chassis_power_w = power_monitor.channel[0].power_w,
    .gimbal_power_w = power_monitor.channel[1].power_w,
    .adc_start_count = power_monitor.adc_start_count,
    .adc_success_count = power_monitor.adc_success_count,
    .adc_consecutive_failure_count = power_monitor.adc_consecutive_failure_count,
    .measurement_saturation_risk = power_monitor.channel[0].saturation_risk
  };
  BSP_Critical_Exit(primask);
}

void APP_Power_GetFaultSnapshot(PowerFaultSnapshot_t *snapshot)
{
  uint32_t primask;
  if (!snapshot) return;
  primask = BSP_Critical_Enter();
  *snapshot = (PowerFaultSnapshot_t){
    .power_cut_count = power_monitor.channel[0].power_cut_count,
    .current_overload_count = power_monitor.channel[0].overcurrent_count,
    .gimbal_current_overload_count = power_monitor.channel[1].overcurrent_count,
    .power_cut_active = power_monitor.channel[0].power_cut_active,
    .gimbal_power_cut_count = power_monitor.channel[1].power_cut_count,
    .gimbal_power_cut_active = power_monitor.channel[1].power_cut_active,
    .gimbal_current_overload_active = power_monitor.channel[1].overcurrent_active,
    .gimbal_adc_fault_active = power_monitor.adc_fault_active,
    .gimbal_last_fault = power_monitor.channel[1].last_fault,
    .current_overload_active = power_monitor.channel[0].overcurrent_active,
    .adc_fault_active = power_monitor.adc_fault_active,
    .last_fault = power_monitor.channel[0].last_fault
  };
  BSP_Critical_Exit(primask);
}

static uint8_t APP_Power_SetCurrentLimit(PowerChannel_t channel, uint32_t limit_ma)
{
  uint32_t primask;
  if (limit_ma > APP_POWER_CURRENT_LIMIT_MAX_MA) return 0U;
  primask = BSP_Critical_Enter();
  power_monitor.channel[channel].current_limit_ma = limit_ma;
  power_runtime[channel].overcurrent_elapsed_ms = 0U;
  (void)APP_Power_ClearOvercurrent(channel);
  BSP_Critical_Exit(primask);
  return 1U;
}

static uint8_t APP_Power_SetPowerLimit(PowerChannel_t channel, uint16_t limit_w)
{
  uint32_t primask;
  uint16_t maximum = channel == POWER_CHANNEL_CHASSIS ? APP_POWER_CHASSIS_LIMIT_MAX_W :
                                                        APP_POWER_APPLICATION_LIMIT_MAX_W;
  if (!limit_w || limit_w > maximum) return 0U;
  primask = BSP_Critical_Enter();
  power_monitor.channel[channel].power_limit_w = limit_w;
  power_monitor.channel[channel].power_limit_mw = (uint32_t)limit_w * 1000U;
  BSP_Critical_Exit(primask);
  return 1U;
}

static uint8_t APP_Power_SetBuffer(PowerChannel_t channel, uint16_t energy_deci_j)
{
  uint32_t primask;
  primask = BSP_Critical_Enter();
  if (energy_deci_j > power_monitor.channel[channel].buffer_max_deci_j) {
    BSP_Critical_Exit(primask);
    return 0U;
  }
  power_monitor.channel[channel].buffer_deci_j = energy_deci_j;
  power_monitor.channel[channel].buffer_mj = (uint32_t)energy_deci_j * 100U;
  power_runtime[channel].energy_remainder = 0;
  BSP_Critical_Exit(primask);
  return 1U;
}

uint8_t APP_Power_SetApplicationPowerLimit(uint16_t limit_w)
{
  return APP_Power_SetChassisPowerLimitMilliwatt((uint32_t)limit_w * 1000U);
}
uint8_t APP_Power_SetChassisPowerLimitMilliwatt(uint32_t limit_mw)
{
  if (!limit_mw || limit_mw > APP_POWER_CHASSIS_LIMIT_MAX_W * 1000U) return 0U;
  uint32_t mask = BSP_Critical_Enter();
  volatile PowerChannelState_t *s = &power_monitor.channel[POWER_CHANNEL_CHASSIS];
  s->power_limit_mw = limit_mw;
  s->power_limit_w = (uint16_t)(limit_mw / 1000U);
  s->buffer_max_mj = limit_mw * APP_POWER_BUFFER_SECONDS;
  s->buffer_max_deci_j = (uint16_t)(s->buffer_max_mj / 100U);
  if (s->buffer_mj > s->buffer_max_mj) s->buffer_mj = s->buffer_max_mj;
  s->buffer_deci_j = (uint16_t)(s->buffer_mj / 100U);
  power_runtime[POWER_CHANNEL_CHASSIS].energy_remainder = 0;
  BSP_Critical_Exit(mask);
  return 1U;
}
uint8_t APP_Power_SetGimbalPowerLimit(uint16_t limit_w)
{
  return APP_Power_SetPowerLimit(POWER_CHANNEL_GIMBAL, limit_w);
}
uint8_t APP_Power_SetApplicationBufferEnergy(uint16_t energy_deci_j)
{
  return APP_Power_SetBuffer(POWER_CHANNEL_CHASSIS, energy_deci_j);
}
uint8_t APP_Power_SetGimbalBufferEnergy(uint16_t energy_deci_j)
{
  return APP_Power_SetBuffer(POWER_CHANNEL_GIMBAL, energy_deci_j);
}
uint8_t APP_Power_SetSafetyCurrentLimit(uint32_t limit_ma)
{
  return APP_Power_SetCurrentLimit(POWER_CHANNEL_CHASSIS, limit_ma);
}
uint8_t APP_Power_SetGimbalCurrentLimit(uint32_t limit_ma)
{
  return APP_Power_SetCurrentLimit(POWER_CHANNEL_GIMBAL, limit_ma);
}
uint8_t APP_Power_ForceChassisState(PowerSwitchState_t state)
{
  return APP_Power_SetOutputState(POWER_CHANNEL_CHASSIS, state);
}
uint8_t APP_Power_ForceReservedState(PowerSwitchState_t state)
{
  return APP_Power_SetOutputState(POWER_CHANNEL_OTHER, state);
}
uint8_t APP_Power_RequestChassisOn(void)
{
  return APP_Power_ForceChassisState(POWER_SWITCH_ON);
}
uint8_t APP_Power_RequestReservedOn(void)
{
  return APP_Power_ForceReservedState(POWER_SWITCH_ON);
}

uint8_t APP_Power_ClearChannelOvercurrent(PowerChannel_t channel)
{
  if ((uint32_t)channel >= POWER_CHANNEL_COUNT) return 0U;
  uint32_t mask = BSP_Critical_Enter();
  uint8_t accepted = APP_Power_ClearOvercurrent(channel);
  BSP_Critical_Exit(mask);
  return accepted;
}

uint8_t APP_Power_SetControlEnabled(PowerChannel_t channel, uint8_t enabled)
{
  if ((uint32_t)channel >= POWER_CHANNEL_COUNT || enabled > 1U) return 0U;
  /* 非底盘只做过流保护，不允许功率/缓冲断电。 */
  if (channel == POWER_CHANNEL_OTHER && enabled) return 0U;
  uint32_t mask = BSP_Critical_Enter();
  power_monitor.channel[channel].power_control_enabled = enabled;
  if (!enabled) power_monitor.channel[channel].power_limit_exceeded = 0U;
  BSP_Critical_Exit(mask);
  return 1U;
}

__attribute__((weak)) void APP_Power_OverLimitCallback(void)
{
}

uint8_t APP_Power_GetEmergency(void) { return emergency_mode; }
uint8_t APP_Power_SetEmergency(uint8_t enabled)
{
  if (enabled > 1U) return 0U;
  uint32_t key = BSP_Critical_Enter();
  if (enabled != emergency_mode) {
    emergency_mode = enabled;
    if (enabled) {
      for (uint8_t i=0; i<POWER_CHANNEL_COUNT; i++) {
        power_monitor.channel[i].overcurrent_active = 0U;
        power_monitor.channel[i].power_cut_active = 0U;
        power_monitor.channel[i].power_limit_exceeded = 0U;
        power_runtime[i].overcurrent_elapsed_ms = 0U;
        power_runtime[i].cut_remaining_ms = 0U;
      }
      /* 不开MOS、不补能量、不清ADC故障/历史计数；主控另发输出意图。 */
    } else if (power_monitor.adc_fault_active) {
      for (uint8_t i=0; i<POWER_CHANNEL_COUNT; i++)
        APP_Power_SetState((PowerChannel_t)i, POWER_SWITCH_OFF);
    }
  }
  BSP_Critical_Exit(key);
  return 1U;
}
