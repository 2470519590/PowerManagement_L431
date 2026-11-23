#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "stm32l4xx_hal.h"
#include "../Bsp/bsp_power_link.c"

Timer timer;
Channel ch2, ch5;
Dma dma;
Selector selector;
Rcc rcc;
Gpio test_gpio;
uint32_t primask;
static unsigned generated, cross_at;
uint32_t HAL_RCC_GetPCLK1Freq(void) { return 32000000; }
void HAL_GPIO_WritePin(Gpio *p, uint32_t a, uint32_t b) { (void)p; (void)a; (void)b; }
void HAL_GPIO_Init(Gpio *p, GPIO_InitTypeDef *i) { (void)p; (void)i; }
void HAL_NVIC_SetPriority(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
void HAL_NVIC_EnableIRQ(uint32_t a) { (void)a; }
void PowerFsk_Init(PowerFsk_t *p, uint32_t hz) { (void)p; (void)hz; }
uint8_t PowerFsk_Write(PowerFsk_t *p, const uint8_t *d, uint16_t n) { (void)p; (void)d; (void)n; return 1; }
uint32_t PowerFsk_NextPeriod(PowerFsk_t *p)
{
  (void)p;
  if (++generated == cross_at) ch2.CNDTR = 512; /* DMA wraps while generating. */
  return 1000 + generated;
}
static void Reset(void)
{
  memset(periods, 0, sizeof(periods));
  power_link_diagnostics = (BSP_PowerLinkDiagnostics_t){0};
  pending_valid = 0; generated = cross_at = primask = 0;
}
static void AssertHalf(unsigned half, unsigned base)
{
  for (unsigned i = 0; i < 256; i++) assert(periods[half * 256 + i] == (base ? base + i : 0));
}
int main(void)
{
  Reset();
  dma.ISR = DMA_ISR_HTIF2; ch2.CNDTR = 240;
  BSP_PowerLink_Service(); AssertHalf(0, 1000); AssertHalf(1, 0);
  assert(primask == 0 && power_link_diagnostics.dma_blocks == 1);
  dma.ISR = DMA_ISR_TCIF2; ch2.CNDTR = 500;
  primask = 1;
  BSP_PowerLink_Service(); AssertHalf(1, 1256); assert(primask == 1);

  for (unsigned live = 0; live < 2; live++) {
    Reset(); dma.ISR = DMA_ISR_HTIF2 | DMA_ISR_TCIF2;
    ch2.CNDTR = live ? 200 : 500;
    BSP_PowerLink_Service(); AssertHalf(live, 0); AssertHalf(1 - live, 1000);
    assert(power_link_diagnostics.dma_discontinuities == 1);
  }
  Reset(); dma.ISR = DMA_ISR_HTIF2; ch2.CNDTR = 2; cross_at = 128;
  BSP_PowerLink_Service(); AssertHalf(0, 0); AssertHalf(1, 0);
  assert(pending_valid && generated == 256);
  dma.ISR = DMA_ISR_TCIF2; ch2.CNDTR = 500;
  BSP_PowerLink_Service(); AssertHalf(0, 0); AssertHalf(1, 1000);
  assert(!pending_valid && generated == 256 && power_link_diagnostics.dma_discontinuities == 1);

  Reset(); dma.ISR = DMA_ISR_HTIF2; ch2.CNDTR = 16;
  BSP_PowerLink_Service(); assert(pending_valid); AssertHalf(0, 0);
  dma.ISR = DMA_ISR_TCIF2; ch2.CNDTR = 500;
  BSP_PowerLink_Service(); AssertHalf(0, 0); AssertHalf(1, 1000);
  puts("DMA normal, both flags, generation crossing, near-boundary commit and PRIMASK: PASS");
}
