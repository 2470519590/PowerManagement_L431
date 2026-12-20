#include "app_power_link.h"
#include "power_frame.h"
#include "bsp_power_link.h"
#include "bsp_uart.h"
#include "app_power.h"
#include "app_power_config.h"
#include "power_can.h"
#include "stm32l4xx_hal.h"

static uint32_t next_fast, next_status;
static uint8_t sequence;
volatile APP_PowerLinkDiagnostics_t power_telemetry_diagnostics;

static void Send(uint8_t command, const uint8_t *data, uint8_t length)
{
  uint8_t frame[POWER_FRAME_MAX_SIZE];
  uint8_t size = PowerFrame_Encode(frame, sequence++, command, data, length);
  if (!BSP_Uart_Send(frame, size)) ++power_telemetry_diagnostics.digital_queue_full;
  if (!BSP_PowerLink_Send(frame, size)) ++power_telemetry_diagnostics.fsk_queue_full;
  ++power_telemetry_diagnostics.frames;
}

static void SendPower(uint8_t command, uint32_t current_ma)
{
  uint16_t voltage = APP_Power_GetBusVoltage();
  uint16_t current = (uint16_t)current_ma;
  uint8_t data[4] = {(uint8_t)voltage, (uint8_t)(voltage >> 8U),
                     (uint8_t)current, (uint8_t)(current >> 8U)};
  Send(command, data, sizeof(data));
}

void APP_PowerLink_Init(void)
{
  sequence = 0U;
  power_telemetry_diagnostics = (APP_PowerLinkDiagnostics_t){0};
  BSP_Uart_Init();
  BSP_PowerLink_Init();
  next_fast = HAL_GetTick() + 100U;
  next_status = HAL_GetTick() + 1000U;
}

void APP_PowerLink_Task(void)
{
  uint32_t now = HAL_GetTick();
  BSP_Uart_Task();
  if ((int32_t)(now - next_fast) >= 0) {
    PowerMonitorState_t state;
    APP_Power_GetStateSnapshot(&state);
    if (now - next_fast >= 100U) ++power_telemetry_diagnostics.deadline_late;
    next_fast += 100U;
    SendPower(0x02U, state.channel[POWER_CHANNEL_CHASSIS].current_avg_ma);
    SendPower(0x03U, state.channel[POWER_CHANNEL_OTHER].current_avg_ma);
    const uint8_t energy[3] = {
      (uint8_t)state.channel[POWER_CHANNEL_CHASSIS].power_limit_w,
      (uint8_t)(state.channel[POWER_CHANNEL_CHASSIS].buffer_max_mj / 1000U),
      (uint8_t)(state.channel[POWER_CHANNEL_CHASSIS].buffer_deci_j / 10U)
    };
    Send(0x04U, energy, sizeof(energy));
  }
  if ((int32_t)(now - next_status) >= 0) {
    next_status += 1000U;
    uint8_t data[2];
    APP_PowerCan_GetStatus(data);
    Send(0x01U, data, sizeof(data));
  }
}
