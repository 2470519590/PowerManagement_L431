#include <assert.h>
#include <stdio.h>
#include "../Application/Power/app_power.c"

static uint8_t output[2];
uint32_t BSP_Critical_Enter(void) { return 0; }
void BSP_Critical_Exit(uint32_t mask) { (void)mask; }
void BSP_Power_Init(void) { output[0] = output[1] = 0; }
void BSP_Power_ChassisSet(uint8_t on) { output[0] = on; }
void BSP_Power_OtherSet(uint8_t on) { output[1] = on; }
uint8_t BSP_Time_Register1msCallback(BSP_Time1msCallback_t cb) { (void)cb; return 1; }
uint8_t BSP_Adc_Calibrate(void) { return 1; }
void BSP_Adc_RegisterSampleCallback(BSP_AdcSampleCallback_t cb) { (void)cb; }
BSP_AdcStatus_t BSP_Adc_StartPair(void) { return BSP_ADC_STATUS_OK; }

static void settle(uint32_t current_ma)
{
  power_runtime[0].sum_w = (uint64_t)current_ma * APP_POWER_BUS_VOLTAGE_MV / 1000000U;
  power_runtime[0].sum_ma = current_ma;
  power_runtime[0].samples = 1;
  APP_Power_Settle(POWER_CHANNEL_CHASSIS);
}
int main(void)
{
  APP_Power_Init(0);
  volatile PowerChannelState_t *s = &power_monitor.channel[0];
  assert(output[0] && output[1] && s->power_control_enabled);
  assert(s->power_limit_mw == 25000 && s->buffer_max_mj == 75000 && s->buffer_mj == 75000);
  assert(!power_monitor.channel[1].power_control_enabled);
  assert(!APP_Power_SetControlEnabled(POWER_CHANNEL_OTHER, 1));
  /* 3 A -> 35.940 W: 0.8*0.1*(25-35.94) = -875.2 mJ. */
  settle(3000); assert(s->buffer_mj == 74125 && s->power_limit_exceeded);
  for (int i=0;i<4;i++) settle(3000);
  assert(s->buffer_mj == 70624); /* Residues retain sub-mJ differences. */
  /* 1 A -> 11.980 W: restore 1041.6 mJ per period. */
  settle(1000); assert(s->buffer_mj == 71665 && !s->power_limit_exceeded);
  for (int i=0;i<10;i++) settle(0);
  assert(s->buffer_mj == 75000);
  assert(APP_Power_SetChassisPowerLimitMilliwatt(17500));
  assert(s->buffer_mj == 52500 && s->buffer_max_mj == 52500);
  assert(s->power_limit_mw == 17500); /* No half-watt truncation in the energy algorithm. */
  assert(APP_Power_SetChassisPowerLimitMilliwatt(25000));
  assert(s->buffer_mj == 52500); /* Increasing limit does not refill energy. */
  assert(APP_Power_SetApplicationBufferEnergy(1));
  settle(3000); assert(s->power_cut_active && !output[0] && output[1] && s->buffer_mj == 0);
  settle(0); assert(s->buffer_mj == 0); /* No refill during the six-second cut. */
  for (unsigned i=0;i<5999;i++) {
    APP_Power_Tick1ms();
    /* Keep ADC unrelated to this timer-only scenario. */
    power_pair_started = 0;
  }
  assert(s->power_cut_active && !output[0]);
  APP_Power_Tick1ms();
  assert(!s->power_cut_active && output[0] && s->buffer_mj == 18750);
  assert(APP_Power_SetApplicationBufferEnergy(0));
  settle(3000); assert(s->power_cut_active);
  assert(APP_Power_SetOutputState(POWER_CHANNEL_CHASSIS, POWER_SWITCH_OFF));
  for (unsigned i=0;i<6000;i++) { power_pair_started = 0; APP_Power_Tick1ms(); }
  assert(!output[0] && output[1]); /* Manual OFF is retained through recovery. */
  assert(APP_Power_SetApplicationBufferEnergy(750));
  APP_Power_SetBusVoltage(10000);
  settle(3000);
  assert(s->buffer_mj == 74600);
  for (unsigned i=0;i<999;i++) { power_pair_started = 0; APP_Power_Tick1ms(); }
  assert(APP_Power_GetBusVoltage() == 10000);
  power_pair_started = 0; APP_Power_Tick1ms();
  assert(APP_Power_GetBusVoltage() == APP_POWER_BUS_VOLTAGE_MV);
  APP_Power_SetBusVoltage(12300);
  APP_Power_SetBusVoltage(0);
  assert(APP_Power_GetBusVoltage() == APP_POWER_BUS_VOLTAGE_MV);
  puts("PDF power: default 25 W/75 J, mW math, signed 80% integration, cap, 6 s cut, quarter recovery: PASS");
}
