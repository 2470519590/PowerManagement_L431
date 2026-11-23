#include "bsp_power_link.h"
#include "power_fsk.h"
#include "stm32l4xx_hal.h"
#ifdef POWER_LINK_TRACE
#include "trace.h"
#define TRACE(event, start, flags, before, after) FskTrace_Service(event, start, flags, before, after)
#else
#define TRACE(event, start, flags, before, after) ((void)0)
#endif

#define PERIOD_COUNT 512U
#define RAM_CODE __attribute__((section(".RamFunc"), noinline))
#define FSK_PORT GPIOC
#define FSK_PIN GPIO_PIN_0
#define FSK_CLOCK_ENABLE() __HAL_RCC_GPIOC_CLK_ENABLE()
static uint32_t periods[PERIOD_COUNT];
/* DMA must not fetch from the busy single-bank Flash. */
static uint32_t levels[2] = { FSK_PIN, (uint32_t)FSK_PIN << 16U };
static uint32_t pending_periods[PERIOD_COUNT / 2U];
static uint8_t pending_valid, pending_half;
static PowerFsk_t fsk;
volatile BSP_PowerLinkDiagnostics_t power_link_diagnostics;

static void Fill(uint32_t start, uint32_t count)
{
  for (uint32_t i = start; i < start + count; ++i)
    periods[i] = PowerFsk_NextPeriod(&fsk) - 1U;
}

void BSP_PowerLink_Init(void)
{
  GPIO_InitTypeDef gpio = {0};
  uint32_t timer_hz = HAL_RCC_GetPCLK1Freq();
  if ((RCC->CFGR & RCC_CFGR_PPRE1) != 0U) timer_hz *= 2U;
  power_link_diagnostics = (BSP_PowerLinkDiagnostics_t){0};
  power_link_diagnostics.timer_hz = timer_hz;
  PowerFsk_Init(&fsk, timer_hz);
  pending_valid = 0U;
  uint32_t first = PowerFsk_NextPeriod(&fsk) - 1U;
  Fill(0U, PERIOD_COUNT);
  FSK_CLOCK_ENABLE();
  __HAL_RCC_DMA1_CLK_ENABLE();
  __HAL_RCC_TIM2_CLK_ENABLE();
  gpio.Pin = FSK_PIN;
  gpio.Mode = GPIO_MODE_OUTPUT_PP;
  gpio.Pull = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  HAL_GPIO_WritePin(FSK_PORT, FSK_PIN, GPIO_PIN_RESET);
  HAL_GPIO_Init(FSK_PORT, &gpio);

  /* TIM2_UP -> DMA1 CH2/request4 -> ARR; CC1 -> CH5/request4 -> GPIOC BSRR.
     ARR has no preload: each update loads the next half-cycle duration.
     CC1 at CNT=1 toggles FSK_PIN once per half-cycle, including while idle. */
  TIM2->CR1 = 0U;
  TIM2->PSC = 0U;
  TIM2->ARR = first;
  TIM2->CCR1 = 1U;
  TIM2->CCMR1 = 0U;
  TIM2->CCER = TIM_CCER_CC1E;
  TIM2->EGR = TIM_EGR_UG;
  TIM2->SR = 0U;
  DMA1_Channel2->CCR = 0U;
  DMA1_Channel5->CCR = 0U;
  MODIFY_REG(DMA1_CSELR->CSELR, DMA_CSELR_C2S | DMA_CSELR_C5S,
             (4U << DMA_CSELR_C2S_Pos) | (4U << DMA_CSELR_C5S_Pos));
  DMA1_Channel2->CPAR = (uint32_t)&TIM2->ARR;
  DMA1_Channel2->CMAR = (uint32_t)periods;
  DMA1_Channel2->CNDTR = PERIOD_COUNT;
  DMA1_Channel5->CPAR = (uint32_t)&FSK_PORT->BSRR;
  DMA1_Channel5->CMAR = (uint32_t)levels;
  DMA1_Channel5->CNDTR = 2U;
  DMA1->IFCR = DMA_IFCR_CGIF2 | DMA_IFCR_CGIF5;
  __DMB();
  const uint32_t mode = DMA_CCR_DIR | DMA_CCR_CIRC | DMA_CCR_MINC |
                        DMA_CCR_PSIZE_1 | DMA_CCR_MSIZE_1 | DMA_CCR_PL_1;
  DMA1_Channel2->CCR = mode | DMA_CCR_HTIE | DMA_CCR_TCIE | DMA_CCR_TEIE | DMA_CCR_EN;
  DMA1_Channel5->CCR = mode | DMA_CCR_TEIE | DMA_CCR_EN;
  HAL_NVIC_SetPriority(DMA1_Channel2_IRQn, 5U, 0U);
  HAL_NVIC_EnableIRQ(DMA1_Channel2_IRQn);
  HAL_NVIC_SetPriority(DMA1_Channel5_IRQn, 5U, 0U);
  HAL_NVIC_EnableIRQ(DMA1_Channel5_IRQn);
  TIM2->DIER = TIM_DIER_UDE | TIM_DIER_CC1DE;
  TIM2->CR1 = TIM_CR1_CEN;
}

uint8_t BSP_PowerLink_Send(const uint8_t *data, uint16_t length)
{
  if (!PowerFsk_Write(&fsk, data, length)) {
    ++power_link_diagnostics.fsk_queue_full;
    return 0U;
  }
  ++power_link_diagnostics.fsk_frames;
  return 1U;
}

RAM_CODE void BSP_PowerLink_Service(void)
{
#ifdef POWER_LINK_TRACE
  uint32_t started = DWT->CYCCNT;
  uint32_t entry_remaining = DMA1_Channel2->CNDTR;
#endif
  /* One owner: DMA IRQ normally, Flash polling with IRQs already masked. */
  uint32_t flags = DMA1->ISR;
  if (flags & DMA_ISR_TEIF2) {
    DMA1->IFCR = DMA_IFCR_CTEIF2;
    ++power_link_diagnostics.dma_errors;
  }
  uint32_t events = flags & (DMA_ISR_HTIF2 | DMA_ISR_TCIF2);
  if (events == (DMA_ISR_HTIF2 | DMA_ISR_TCIF2)) {
    TRACE(3, started, flags, entry_remaining, DMA1_Channel2->CNDTR);
    ++power_link_diagnostics.dma_refill_late;
    ++power_link_diagnostics.dma_discontinuities;
  }
  if (events) {
    DMA1->IFCR = events;
    /* CNDTR identifies the live half even when both event flags are set. */
    uint8_t inactive = DMA1_Channel2->CNDTR > PERIOD_COUNT / 2U ? 1U : 0U;
    if (pending_valid && pending_half != inactive) {
      TRACE(4, started, flags, entry_remaining, DMA1_Channel2->CNDTR);
      ++power_link_diagnostics.dma_refill_late;
      ++power_link_diagnostics.dma_discontinuities;
    }
    pending_half = inactive;
    if (!pending_valid) {
#ifdef POWER_LINK_TRACE
      uint32_t generation_start = DWT->CYCCNT;
      uint32_t minimum = UINT32_MAX, maximum = 0;
#endif
      for (uint32_t i = 0U; i < PERIOD_COUNT / 2U; ++i) {
        pending_periods[i] = PowerFsk_NextPeriod(&fsk) - 1U;
#ifdef POWER_LINK_TRACE
        uint32_t period = pending_periods[i] + 1U;
        if (period < minimum) minimum = period;
        if (period > maximum) maximum = period;
#endif
      }
#ifdef POWER_LINK_TRACE
      FskTrace_Periods(minimum, maximum);
#endif
      TRACE(1, generation_start, flags, entry_remaining, DMA1_Channel2->CNDTR);
      pending_valid = 1U;
    }
  }
  if (pending_valid) {
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
#ifdef POWER_LINK_EDGE_TRACE
    FskEdge_Blackout();
#endif
    uint32_t remaining = DMA1_Channel2->CNDTR;
    uint8_t inactive = remaining > PERIOD_COUNT / 2U ? 1U : 0U;
    uint32_t until_boundary = inactive ? remaining - PERIOD_COUNT / 2U : remaining;
    /* Commit is 256 RAM words with IRQs masked. Reserve 32 half-cycles
       (~532 us at 30 kHz), over 16000 CPU clocks at the supported 32 MHz.
       The linked RAM copy loop uses fewer than 6000 clocks, including DMA.
       If generation crossed a boundary, retain the block for the next event. */
    if (pending_half == inactive && until_boundary > 32U) {
#ifdef POWER_LINK_TRACE
      uint32_t commit_start = DWT->CYCCNT;
#endif
      uint32_t start = pending_half * (PERIOD_COUNT / 2U);
      for (uint32_t i = 0U; i < PERIOD_COUNT / 2U; ++i)
        periods[start + i] = pending_periods[i];
      __DMB();
      pending_valid = 0U;
      ++power_link_diagnostics.dma_blocks;
      TRACE(2, commit_start, flags, remaining, DMA1_Channel2->CNDTR);
    }
    __set_PRIMASK(mask);
  }
  TRACE(0, started, flags, entry_remaining, DMA1_Channel2->CNDTR);
}

void DMA1_Channel2_IRQHandler(void)
{
  BSP_PowerLink_Service();
}

void DMA1_Channel5_IRQHandler(void)
{
  if (DMA1->ISR & DMA_ISR_TEIF5) {
    DMA1->IFCR = DMA_IFCR_CTEIF5;
    ++power_link_diagnostics.dma_errors;
  }
}
