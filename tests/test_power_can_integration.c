#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "power_can.h"
#include "../Application/Power/app_power.c"

static BSP_AdcSampleCallback_t sample_callback;
static uint8_t chassis_on, gimbal_on, queued_valid, transmit_ok;
static uint32_t now;
static BSP_CanFrame_t queued, last_reply;
BSP_CanDiagnostics_t bsp_can_diagnostics;
uint32_t HAL_GetTick(void) { return now; }
uint32_t BSP_Critical_Enter(void) { return 0U; }
void BSP_Critical_Exit(uint32_t key) { (void)key; }
void BSP_Power_Init(void) { chassis_on = gimbal_on = 0U; }
void BSP_Power_ChassisSet(uint8_t enabled) { chassis_on = enabled; }
void BSP_Power_OtherSet(uint8_t enabled) { gimbal_on = enabled; }
uint8_t BSP_Time_Register1msCallback(BSP_Time1msCallback_t cb) { (void)cb; return 1U; }
uint8_t BSP_Adc_Calibrate(void) { return 1U; }
void BSP_Adc_RegisterSampleCallback(BSP_AdcSampleCallback_t cb) { sample_callback = cb; }
BSP_AdcStatus_t BSP_Adc_StartPair(void) { return BSP_ADC_STATUS_OK; }
uint8_t BSP_Watchdog_WasReset(void) { return 0U; }
uint8_t BSP_Can_GetHealth(void) { return 0U; }
uint8_t BSP_Can_Init(void) { bsp_can_diagnostics.ready = 1U; return 1U; }
void BSP_Can_Task(void) {}
uint8_t BSP_Can_Read(BSP_CanFrame_t *r) {
  if (!queued_valid) return 0U;
  *r = queued; queued_valid = 0U; return 1U;
}
uint8_t BSP_Can_SendStart(uint16_t id, const uint8_t *p, uint8_t n) {
  last_reply = (BSP_CanFrame_t){.standard_id = id, .dlc = n};
  if (n != 0U) memcpy(last_reply.data, p, n);
  return transmit_ok;
}
uint8_t BSP_Can_SendPoll(void){return transmit_ok ? BSP_CAN_TX_OK : BSP_CAN_TX_FAILED;}

static void Sample(unsigned count, uint16_t raw)
{
  for (unsigned i = 0U; i < count; ++i) {
    ++now;
    APP_Power_Tick1ms();
    sample_callback(BSP_ADC_CHANNEL_CHASSIS, raw);
    sample_callback(BSP_ADC_CHANNEL_GIMBAL, 200U);
  }
}
static BSP_CanFrame_t Write(uint8_t id, uint32_t value, uint8_t sequence)
{
  BSP_CanFrame_t r = {.standard_id = POWER_CAN_PARAM_WRITE, .dlc = 8U,
    .data = {id, 0U, (uint8_t)value, (uint8_t)(value >> 8U),
             (uint8_t)(value >> 16U), (uint8_t)(value >> 24U), sequence, 0U}};
  return r;
}
static void Deliver(BSP_CanFrame_t request)
{
  queued = request; queued_valid = 1U;
  APP_PowerCan_Task();
  assert(last_reply.standard_id == POWER_CAN_PARAM_ACK && last_reply.data[7] == 0U);
}
int main(void)
{
  APP_Power_Init(0U);
  APP_PowerCan_Init();
  /* The real CAN dispatcher must route channel 1 independently of chassis. */
  transmit_ok = 1U;
  BSP_CanFrame_t output = Write(4U, 0U, 10U);
  output.data[1] = 1U;
  Deliver(output);
  assert(chassis_on && !gimbal_on && last_reply.data[2] == 0U);
  BSP_CanFrame_t status = {.standard_id = POWER_CAN_STATUS_QUERY}, state_reply;
  assert(APP_PowerCan_Handle(&status, &state_reply));
  assert((state_reply.data[0] & 12U) == 4U);
  output.data[2] = 1U; output.data[6]++;
  Deliver(output);
  assert(chassis_on && gimbal_on && last_reply.data[2] == 1U);
  BSP_CanFrame_t both={.standard_id=0x33A,.dlc=8,.data={3,0,1}}, out_ack;
  assert(APP_PowerCan_Handle(&both,&out_ack));
  assert(!chassis_on && !gimbal_on && out_ack.data[3]==0 && out_ack.data[4]==0);
  both.data[1]=3; both.data[2]++;
  assert(APP_PowerCan_Handle(&both,&out_ack));
  assert(chassis_on && gimbal_on && out_ack.data[4]==3);
  /* Cached old success cannot reopen a newly tripped channel. */
  assert(APP_Power_SetOutputState(POWER_CHANNEL_OTHER,POWER_SWITCH_OFF));
  assert(APP_PowerCan_Handle(&both,&out_ack)); assert(!gimbal_on && out_ack.data[4]==1);
  both.data[2]++; assert(APP_PowerCan_Handle(&both,&out_ack)); assert(gimbal_on);
  APP_PowerCan_Init();
  /* Lost ACK: retrying an energy assignment must not refill spent energy. */
  assert(APP_Power_SetApplicationPowerLimit(1U));
  assert(APP_Power_SetControlEnabled(POWER_CHANNEL_CHASSIS, 1U));
  BSP_CanFrame_t energy = Write(3U, 30U, 255U);
  transmit_ok = 0U;
  Deliver(energy);
  assert(power_can_diagnostics.tx_failed == 1U);
  BSP_CanFrame_t original_reply = last_reply;
  Sample(100U, 200U);
  uint16_t remaining = power_monitor.channel[0].buffer_deci_j;
  assert(remaining < 30U);
  BSP_CanFrame_t read = {.standard_id = POWER_CAN_ENERGY_QUERY, .dlc = 1U}, reply;
  assert(APP_PowerCan_Handle(&read, &reply)); /* Queries do not discard the write ACK. */
  transmit_ok = 1U;
  Deliver(energy);
  assert(power_monitor.channel[0].buffer_deci_j == remaining);
  assert(!memcmp(last_reply.data, original_reply.data, 8U));
  energy.data[6] = 0U; /* Sequence wrap starts a new command. */
  Deliver(energy);
  assert(power_monitor.channel[0].buffer_deci_j == 30U);
  energy.data[2] = 29U; /* Full request, not just sequence, identifies a retry. */
  Deliver(energy);
  assert(power_monitor.channel[0].buffer_deci_j == 29U);

  /* Replayed current-limit writes must not restart the 200 ms trip interval. */
  APP_Power_Init(0U);
  APP_PowerCan_Init();
  BSP_CanFrame_t limit = Write(2U, 5000U, 1U);
  Deliver(limit);
  Sample(199U, 1300U);
  assert(chassis_on && power_runtime[0].overcurrent_elapsed_ms == 199U);
  Deliver(limit);
  assert(power_runtime[0].overcurrent_elapsed_ms == 199U);
  Sample(1U, 1300U);
  assert(!chassis_on && gimbal_on && power_monitor.channel[0].overcurrent_active);

  /* A failed operation is also one completed transaction, until a new sequence. */
  BSP_CanFrame_t clear = Write(5U, 0U, 2U);
  assert(APP_PowerCan_Handle(&clear, &reply) && reply.data[7] == 2U);
  Sample(1U, 200U);
  assert(APP_PowerCan_Handle(&clear, &reply) && reply.data[7] == 2U);
  assert(power_monitor.channel[0].overcurrent_active);
  clear.data[6]++;
  assert(APP_PowerCan_Handle(&clear, &reply) && reply.data[7] == 0U);
  assert(!power_monitor.channel[0].overcurrent_active);

  assert(APP_Power_SetApplicationPowerLimit(42U));
  assert(!APP_Power_SetApplicationPowerLimit(43U));
  assert(power_monitor.channel[0].power_limit_w == 42U);
  assert(APP_Power_SetGimbalPowerLimit(1000U));
  /* Milliwatt updates retain exact energy capacity; wire format remains v1-compatible. */
  BSP_CanFrame_t precision = Write(7U, 17500U, 40U);
  Deliver(precision);
  assert(power_monitor.channel[0].power_limit_mw == 17500U);
  assert(power_monitor.channel[0].buffer_max_mj == 52500U);
  /* 动态容量：降档只裁余量，不立即关MOS；升档不免费补满缓冲。 */
  assert(APP_Power_SetChassisPowerLimitMilliwatt(25000U));
  assert(APP_Power_SetApplicationBufferEnergy(500U));
  assert(APP_Power_SetOutputState(POWER_CHANNEL_CHASSIS,POWER_SWITCH_ON));
  assert(chassis_on);
  uint8_t was_on=chassis_on;
  assert(APP_Power_SetChassisPowerLimitMilliwatt(10000U));
  assert(power_monitor.channel[0].buffer_max_mj==30000U);
  assert(power_monitor.channel[0].buffer_mj==30000U && chassis_on==was_on);
  assert(APP_Power_SetChassisPowerLimitMilliwatt(25000U));
  assert(power_monitor.channel[0].buffer_max_mj==75000U);
  assert(power_monitor.channel[0].buffer_mj==30000U && chassis_on==was_on);
  assert(APP_Power_SetChassisPowerLimitMilliwatt(17500U));
  assert(APP_PowerCan_Handle(&read, &reply));
  assert((reply.data[4] | (reply.data[5] << 8U)) == 525U);
  precision.data[1] = 1U; precision.data[6]++;
  assert(APP_PowerCan_Handle(&precision, &reply) && reply.data[7] == 1U);
  precision = Write(6U, 1U, 42U); precision.data[1] = 1U;
  assert(APP_PowerCan_Handle(&precision, &reply) && reply.data[7] == 2U);
  assert(!power_monitor.channel[1].power_control_enabled);
  BSP_CanFrame_t emergency=Write(8,1,60);
  Deliver(emergency);assert(APP_Power_GetEmergency());
  assert(APP_Power_SetOutputs(3,0));
  Deliver(emergency);assert(!chassis_on && !gimbal_on); /* repeated mode never opens */
  BSP_CanFrame_t mode_read={.standard_id=POWER_CAN_PARAM_READ,.dlc=8,.data={8,0}};
  assert(APP_PowerCan_Handle(&mode_read,&reply) && reply.data[2]==1 && !reply.data[7]);
  mode_read.data[1]=1;assert(APP_PowerCan_Handle(&mode_read,&reply) && reply.data[7]==1);
  /* ESP-only reboot: repeated08 ends old output transaction, even if08 itself is cached. */
  both=(BSP_CanFrame_t){.standard_id=0x33A,.dlc=8,.data={3,3,1}};
  assert(APP_PowerCan_Handle(&both,&out_ack));assert(chassis_on && gimbal_on);
  assert(APP_Power_SetOutputs(3,0));
  Deliver(emergency); /* same08 payload as before, must invalidate old33A cache */
  assert(APP_PowerCan_Handle(&both,&out_ack));assert(chassis_on && gimbal_on);
  assert(APP_PowerCan_Handle(&status,&reply) && reply.data[7]==1);
  APP_PowerCan_Init();
  assert(APP_PowerCan_Handle(&status,&reply) && reply.data[7]==0);
  emergency=Write(8,0,61);Deliver(emergency);
  assert(APP_PowerCan_Handle(&status,&reply) && reply.data[6]==0 && reply.data[7]==1);
  bsp_can_diagnostics.ready = 0U; APP_PowerCan_Task();
  assert(!power_can_diagnostics.can_ready);
  bsp_can_diagnostics.ready = 1U; APP_PowerCan_Task();
  assert(power_can_diagnostics.can_ready);
  puts("power CAN integration: lost ACK, energy consumption, overcurrent timing, sequence wrap, field range and readiness: PASS");
}
