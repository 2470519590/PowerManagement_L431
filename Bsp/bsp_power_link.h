#ifndef BSP_POWER_LINK_H
#define BSP_POWER_LINK_H
#include <stdint.h>
typedef struct {
  uint32_t fsk_frames;
  uint32_t fsk_queue_full;
  uint32_t dma_blocks;
  uint32_t dma_errors;
  uint32_t dma_refill_late;
  uint32_t timer_hz;
  uint32_t dma_discontinuities;
} BSP_PowerLinkDiagnostics_t;
extern volatile BSP_PowerLinkDiagnostics_t power_link_diagnostics;
void BSP_PowerLink_Init(void);
uint8_t BSP_PowerLink_Send(const uint8_t *data, uint16_t length);
/* RAM-only, serialized by PRIMASK; also polled during single-bank Flash busy. */
void BSP_PowerLink_Service(void);
#endif
