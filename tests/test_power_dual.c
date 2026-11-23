#include <assert.h>
#include <stdio.h>
#include "../Application/Power/app_power.c"
static BSP_AdcSampleCallback_t callback;
static uint8_t chassis_on, gimbal_on;
static BSP_AdcStatus_t adc_result;
uint32_t BSP_Critical_Enter(void) { return 0; }
void BSP_Critical_Exit(uint32_t key) { (void)key; }
void BSP_Power_Init(void) { chassis_on = gimbal_on = 0; }
void BSP_Power_ChassisSet(uint8_t enabled) { chassis_on = enabled; }
void BSP_Power_OtherSet(uint8_t enabled) { gimbal_on = enabled; }
uint8_t BSP_Time_Register1msCallback(BSP_Time1msCallback_t cb) { (void)cb; return 1; }
uint8_t BSP_Adc_Calibrate(void) { return 1; }
void BSP_Adc_RegisterSampleCallback(BSP_AdcSampleCallback_t cb) { callback = cb; }
BSP_AdcStatus_t BSP_Adc_StartPair(void) { return adc_result; }
static void sample(unsigned n, uint16_t a, uint16_t b)
{
  for (unsigned i = 0; i < n; i++) {
    APP_Power_Tick1ms(); callback(BSP_ADC_CHANNEL_CHASSIS, a); callback(BSP_ADC_CHANNEL_GIMBAL, b);
  }
}
static void init_legacy_current(void)
{
  APP_Power_Init(0);
  assert(APP_Power_SetSafetyCurrentLimit(5000));
  assert(APP_Power_SetGimbalCurrentLimit(5000));
}
int main(void)
{
  APP_Power_Init(0);
  assert(chassis_on && gimbal_on);
  assert(power_monitor.channel[0].current_limit_ma == 6000);
  assert(power_monitor.channel[1].current_limit_ma == 6000);
  assert(power_monitor.channel[0].power_control_enabled);
  assert(!power_monitor.channel[1].power_control_enabled);
  sample(199, 1600, 1600); /* Both channels ~6.44 A; 199 ms must not trip, 200 ms must trip. */
  assert(chassis_on && gimbal_on);
  sample(1, 1600, 1600);
  assert(!chassis_on && !gimbal_on);

  init_legacy_current(); assert(chassis_on && gimbal_on);
  assert(APP_Power_SetOutputState(POWER_CHANNEL_CHASSIS, POWER_SWITCH_OFF));
  assert(!chassis_on && gimbal_on);
  assert(APP_Power_SetOutputState(POWER_CHANNEL_OTHER, POWER_SWITCH_OFF));
  assert(!chassis_on && !gimbal_on);
  assert(APP_Power_SetOutputState(POWER_CHANNEL_CHASSIS, POWER_SWITCH_ON));
  assert(chassis_on && !gimbal_on);
  assert(APP_Power_SetOutputState(POWER_CHANNEL_OTHER, POWER_SWITCH_ON));
  assert(!APP_Power_SetOutputState(POWER_CHANNEL_COUNT, POWER_SWITCH_OFF));
  assert(!APP_Power_SetOutputState(POWER_CHANNEL_OTHER, (PowerSwitchState_t)2));
  PowerMonitorState_t state;
  APP_Power_GetStateSnapshot(&state);
  assert(state.channel[0].switch_state == POWER_SWITCH_ON &&
         state.channel[1].switch_state == POWER_SWITCH_ON);
  /* raw 1300 converts above 5 A; raw 200 remains below. */
  sample(199, 200, 1300); assert(chassis_on && gimbal_on);
  sample(1, 200, 1300); assert(chassis_on && !gimbal_on);
  assert(power_monitor.channel[POWER_CHANNEL_GIMBAL].overcurrent_count == 1);
  assert(!APP_Power_RequestReservedOn());
  sample(10, 200, 200); assert(!gimbal_on);
  assert(APP_Power_SetGimbalCurrentLimit(5000)); assert(APP_Power_RequestReservedOn());
  sample(200, 1300, 200); assert(!chassis_on && gimbal_on);
  assert(!APP_Power_RequestChassisOn());
  init_legacy_current(); sample(150, 1300, 1300); sample(1, 200, 200);
  sample(199, 1300, 1300); assert(chassis_on && gimbal_on);
  sample(1, 1300, 1300); assert(!chassis_on && !gimbal_on);
  APP_Power_Init(1); assert(!chassis_on && !gimbal_on);
  init_legacy_current(); adc_result = BSP_ADC_STATUS_ERROR;
  for (unsigned i = 0; i < 3; i++) APP_Power_Tick1ms();
  assert(!chassis_on && !gimbal_on);
  assert(power_monitor.adc_fault_active);
  assert(!APP_Power_RequestChassisOn() && !APP_Power_RequestReservedOn());
  adc_result = BSP_ADC_STATUS_OK; init_legacy_current();
  for (unsigned i = 0; i < 4; i++) APP_Power_Tick1ms();
  assert(!chassis_on && !gimbal_on);
  power_debug[0].command = POWER_DEBUG_ON;
  APP_Power_Process();
  assert(!power_debug[0].accepted && !chassis_on);

  init_legacy_current();
  sample(100, 200, 400);
  PowerReportSnapshot_t report;
  uint32_t sequence;
  assert(APP_Power_GetLatestReportSnapshot(&report, &sequence));
  assert(report.chassis_current_avg_ma < report.gimbal_current_avg_ma);
  assert(power_monitor.adc_success_count == 100);
  /* Duplicate callbacks must not count samples or advance trip timing. */
  callback(BSP_ADC_CHANNEL_CHASSIS, 1300);
  callback(BSP_ADC_CHANNEL_GIMBAL, 1300);
  assert(power_monitor.adc_success_count == 100);
  power_debug[1].command = POWER_DEBUG_OFF;
  APP_Power_Process();
  assert(chassis_on && !gimbal_on && power_debug[1].accepted);
  assert(power_debug[1].command == POWER_DEBUG_NONE && power_debug[1].sequence == 1);
  APP_Power_Process();
  assert(power_debug[1].sequence == 1);
  power_debug[1].command = POWER_DEBUG_ON;
  APP_Power_Process();
  assert(gimbal_on && power_debug[1].accepted);
  sample(200, 200, 1300);
  power_debug[1].command = POWER_DEBUG_ON;
  APP_Power_Process();
  assert(!gimbal_on && !power_debug[1].accepted);
  power_debug[1].command = POWER_DEBUG_CLEAR_OVERCURRENT;
  APP_Power_Process();
  assert(!power_debug[1].accepted);
  sample(1, 200, 200);
  power_debug[1].command = POWER_DEBUG_CLEAR_OVERCURRENT;
  APP_Power_Process();
  assert(power_debug[1].accepted && !gimbal_on);
  power_debug[1].command = POWER_DEBUG_ON;
  APP_Power_Process();
  assert(gimbal_on);

  /* One missing pair breaks the continuous overcurrent interval. */
  init_legacy_current();
  sample(199, 1300, 1300);
  APP_Power_Tick1ms();
  sample(1, 1300, 1300);
  assert(chassis_on && gimbal_on);

  /* A manual OFF during a power-cut countdown suppresses automatic restart. */
  power_monitor.channel[0].power_cut_active = 1;
  power_runtime[0].cut_remaining_ms = 2;
  APP_Power_SetState(POWER_CHANNEL_CHASSIS, POWER_SWITCH_OFF);
  assert(APP_Power_ForceChassisState(POWER_SWITCH_OFF));
  sample(2, 200, 200);
  assert(!chassis_on && !power_monitor.channel[0].power_cut_active);
  assert(APP_Power_RequestChassisOn());
  /* CAN enables the existing algorithm per channel; defaults stay off. */
  init_legacy_current();
  assert(power_monitor.channel[0].power_control_enabled && !power_monitor.channel[1].power_control_enabled);
  assert(APP_Power_SetControlEnabled(POWER_CHANNEL_CHASSIS, 1));
  assert(APP_Power_SetApplicationPowerLimit(1));
  assert(APP_Power_SetGimbalPowerLimit(1));
  assert(APP_Power_SetApplicationBufferEnergy(0));
  assert(!APP_Power_SetControlEnabled(POWER_CHANNEL_OTHER, 1));
  sample(100, 200, 200);
  assert(power_monitor.channel[0].power_cut_active && !chassis_on);
  assert(!power_monitor.channel[1].power_cut_active && gimbal_on);
  assert(APP_Power_SetControlEnabled(POWER_CHANNEL_CHASSIS, 0));
  assert(!chassis_on); /* Disable does not bypass an ongoing cut or turn MOS on. */
  assert(!APP_Power_SetControlEnabled(POWER_CHANNEL_CHASSIS, 2));
  assert(APP_Power_ClearChannelOvercurrent(POWER_CHANNEL_GIMBAL));
  /* Emergency clears previous trips/countdown but never opens MOS by itself. */
  power_monitor.channel[1].overcurrent_active=1;
  assert(APP_Power_SetEmergency(1));assert(!chassis_on);
  assert(!power_monitor.channel[0].power_cut_active && !power_monitor.channel[1].overcurrent_active);
  assert(!power_runtime[0].cut_remaining_ms);
  assert(APP_Power_SetOutputs(3,3));
  sample(7000,1600,1600);
  assert(chassis_on && gimbal_on && !power_monitor.channel[0].power_cut_active);
  APP_Power_AdcFault();assert(power_monitor.adc_fault_active && chassis_on && gimbal_on);
  assert(APP_Power_SetOutputs(3,0));assert(!chassis_on && !gimbal_on);
  assert(APP_Power_SetEmergency(1));assert(!chassis_on && !gimbal_on); /* no repeat reopen */
  assert(APP_Power_SetOutputs(3,3));assert(chassis_on && gimbal_on);
  assert(APP_Power_SetEmergency(0));assert(!chassis_on && !gimbal_on); /* normal ADC fault restored */
  APP_Power_Init(1);assert(!APP_Power_GetEmergency() && !chassis_on);
  assert(APP_Power_SetEmergency(1));assert(!chassis_on); /* watchdog restart requires master ON */
  assert(APP_Power_SetOutputs(3,3));assert(chassis_on && gimbal_on);
  puts("dual power protection regression tests passed");
}
