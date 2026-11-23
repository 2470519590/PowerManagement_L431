#include "main.h"
#include "gpio.h"
#include "bsp_power_link.h"
#include "power_frame.h"
#include "bench_payload.h"
#ifdef POWER_LINK_TRACE
#include "trace.h"
#ifndef POWER_LINK_TRACE_END_MS
#define POWER_LINK_TRACE_END_MS 125000U
#endif
#endif

/* Separate entry point: no APP_Power_Init, UART, CAN, Wi-Fi or fabricated ADC data. */
volatile struct { uint32_t frames, queue_failed, fast_index, status_index; } fsk_bench_tx;
static uint8_t sequence;
static void Send(uint8_t command, uint32_t index)
{
  uint8_t data[4], frame[POWER_FRAME_MAX_SIZE];
  uint8_t length = BenchPayload(command, index, data);
  uint8_t size = PowerFrame_Encode(frame, sequence++, command, data, length);
  if (!BSP_PowerLink_Send(frame, size)) ++fsk_bench_tx.queue_failed;
  ++fsk_bench_tx.frames;
}
void SystemClock_Config(void);
int main(void)
{
  HAL_Init();
  SystemClock_Config();
  MX_GPIO_Init(); /* Keep the board's normal GPIO boot levels; no power application starts. */
  BSP_PowerLink_Init();
#ifdef POWER_LINK_TRACE
  uint8_t trace_state = 0;
#endif
  uint32_t next_fast = HAL_GetTick() + 100U;
  uint32_t next_status = HAL_GetTick() + 1000U;
  for (;;) {
#ifdef POWER_LINK_TRACE
    uint32_t trace_ms = HAL_GetTick();
    if (!trace_state && trace_ms >= 5000U) { FskTrace_Init(); trace_state = 1; }
    if (trace_state == 1) {
#ifdef POWER_LINK_TRACE_POLL
      FskTrace_Poll();
#endif
      if (trace_ms >= POWER_LINK_TRACE_END_MS) { FskTrace_Finish(); trace_state = 2; }
    }
#endif
    uint32_t now = HAL_GetTick();
    if ((int32_t)(now - next_fast) >= 0) {
      next_fast += 100U;
      Send(2U, fsk_bench_tx.fast_index);
      Send(3U, fsk_bench_tx.fast_index);
      Send(4U, fsk_bench_tx.fast_index++);
    }
    if ((int32_t)(now - next_status) >= 0) {
      next_status += 1000U;
      Send(1U, fsk_bench_tx.status_index++);
    }
  }
}
