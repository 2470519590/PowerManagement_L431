#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_power_link.h"
#include "app_power.h"
#include "bsp_power_link.h"
#include "power_fsk.h"
#include "power_frame.h"

volatile PowerMonitorState_t power_monitor;
static PowerFsk_t fsk;
static uint32_t now, digital_count[7], analog_count[7], wire_bytes;
static uint8_t last_digital[POWER_FRAME_MAX_SIZE], last_sequence;
static uint16_t last_length;
static uint8_t robot_state = 1;
static uint64_t simulated_edge;
uint32_t HAL_GetTick(void) { return now; }
#include "app_power_config.h"
uint16_t APP_Power_GetBusVoltage(void) { return APP_POWER_BUS_VOLTAGE_MV; }
void APP_Power_GetStateSnapshot(PowerMonitorState_t *snapshot) { *snapshot = power_monitor; }
void APP_PowerCan_GetStatus(uint8_t data[2])
{
  const volatile PowerChannelState_t *c = &power_monitor.channel[0];
  const volatile PowerChannelState_t *g = &power_monitor.channel[1];
  unsigned energy = c->power_cut_active ? 2U : c->power_limit_exceeded ? 1U : 0U;
  data[0] = (power_monitor.adc_fault_active ? 2U : 1U) |
      ((c->switch_state == POWER_SWITCH_ON) << 2U) |
      ((g->switch_state == POWER_SWITCH_ON) << 3U) | (robot_state << 4U) | (energy << 6U);
  data[1] = c->overcurrent_active | (g->overcurrent_active << 1U);
}
void BSP_Uart_Init(void) {}
void BSP_Uart_Task(void) {}
void BSP_PowerLink_Init(void) { PowerFsk_Init(&fsk, 32000000); }
uint8_t BSP_Uart_Send(const uint8_t *data, uint16_t length)
{
  assert(data[6] >= 1 && data[6] <= 4);
  assert(data[4] == last_sequence++);
  if (data[6] == 2 || data[6] == 3) {
    unsigned current = data[6] == 2 ? 1234 : 2345;
    assert(data[7] == 0xCC && data[8] == 0x2E);
    assert((unsigned)(data[9] | (data[10] << 8)) == current);
  }
  if (data[6] == 4) {
    assert(data[7] == 28 && data[8] == 20 && data[9] == 15);
  }
  digital_count[data[6]]++;
  memcpy(last_digital, data, length); last_length = length;
  return 1;
}
uint8_t BSP_PowerLink_Send(const uint8_t *data, uint16_t length)
{
  assert(length == last_length && !memcmp(data, last_digital, length));
  analog_count[data[6]]++;
  wire_bytes += length;
  return PowerFsk_Write(&fsk, data, length);
}

static void Run(uint32_t start)
{
  memset(digital_count, 0, sizeof(digital_count));
  memset(analog_count, 0, sizeof(analog_count));
  wire_bytes = 0; last_sequence = 0; simulated_edge = 0;
  now = start;
  APP_PowerLink_Init();
  /* Allow up to one full DMA buffer of lookahead in front of the wire. */
  for (unsigned ms = 0; ms <= 10000; ++ms) {
    now = start + ms;
    APP_PowerLink_Task();
    uint64_t horizon = (uint64_t)ms * 32000 + 512 * 535;
    while (simulated_edge < horizon) simulated_edge += PowerFsk_NextPeriod(&fsk);
  }
  assert(digital_count[1] == 10 && digital_count[2] == 100);
  assert(digital_count[3] == 100 && digital_count[4] == 100);
  assert(!memcmp(digital_count, analog_count, sizeof(digital_count)));
  assert(wire_bytes == 3910);
  assert(power_telemetry_diagnostics.frames == 310);
  assert(power_telemetry_diagnostics.fsk_queue_full == 0);
  assert(power_telemetry_diagnostics.digital_queue_full == 0);
  assert(power_telemetry_diagnostics.deadline_late == 0);
}

int main(void)
{
  power_monitor.channel[0].current_avg_ma = 1234;
  power_monitor.channel[1].current_avg_ma = 2345;
  power_monitor.channel[0].power_limit_w = 28;
  power_monitor.channel[0].buffer_deci_j = 155;
  power_monitor.channel[0].buffer_max_mj = 20000;
  Run(0);
  puts("10 seconds: 310 matching frames, 3910 bytes, no FSK queue loss: PASS");
  Run(UINT32_MAX - 500);
  puts("HAL tick rollover and sequence rollover: PASS");
  /* At 1 second the status packet is the last scheduled packet. */
  now += 1000;
  power_monitor.adc_fault_active = 1;
  power_monitor.channel[0].overcurrent_active = 1;
  power_monitor.channel[1].switch_state = POWER_SWITCH_OFF;
  power_monitor.channel[0].power_cut_active = 1;
  robot_state = 2;
  APP_PowerLink_Task();
  assert(last_digital[6] == 1);
  assert(last_digital[7] == (2 | 4 | 32 | 128));
  assert(last_digital[8] == 1);
  puts("robot, switch, energy and fault status bits: PASS");
  return 0;
}
