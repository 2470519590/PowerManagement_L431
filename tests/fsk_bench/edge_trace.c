#include "stm32l4xx_hal.h"
#include "trace.h"

typedef struct {
    uint32_t cycle, interval, cnt, arr, gpio, blackout_epoch, dma_isr, remaining;
} EdgeRecord;
typedef struct { uint32_t cycle, interval, cnt, epoch; } Context;
/* An observer, not an input filter. All EXTI interrupts are counted. */
volatile struct {
    uint32_t version, finished, started_ms, ended_ms, irqs, blackout_epoch;
    uint32_t adjacent_visible, crossed_blackout, short_visible, long_visible;
    uint32_t interval_min, interval_max, latency_cnt_max, saved;
    EdgeRecord anomalies[32];
    Context contexts[32][4];
} fsk_edge_trace;
static uint32_t previous_cycle, previous_epoch, previous_cnt;
static uint8_t have_edge;
static Context recent[4];
static unsigned recent_index;

void FskEdge_Init(void)
{
    __HAL_RCC_SYSCFG_CLK_ENABLE();
    /* PC0 remains a push-pull output; only the EXTI port selector changes. */
    MODIFY_REG(SYSCFG->EXTICR[0], SYSCFG_EXTICR1_EXTI0, SYSCFG_EXTICR1_EXTI0_PC);
    EXTI->FTSR1 &= ~1U;
    EXTI->RTSR1 |= 1U;
    EXTI->PR1 = 1U;
    fsk_edge_trace.version = 1;
    fsk_edge_trace.started_ms = HAL_GetTick();
    fsk_edge_trace.interval_min = UINT32_MAX;
    HAL_NVIC_SetPriority(EXTI0_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI0_IRQn);
    EXTI->IMR1 |= 1U;
}

__attribute__((section(".RamFunc"), noinline))
void FskEdge_Blackout(void)
{
    ++fsk_edge_trace.blackout_epoch;
}

/* DWT is sampled at ISR entry. CNT also records interrupt latency relative
   to TIM2 CC1; neither is a hardware input-capture timestamp. */
__attribute__((section(".RamFunc")))
void EXTI0_IRQHandler(void)
{
    uint32_t now = DWT->CYCCNT;
    uint32_t cnt = TIM2->CNT;
    EXTI->PR1 = 1U;
    uint32_t epoch = fsk_edge_trace.blackout_epoch;
    uint32_t interval = now - previous_cycle;
    recent[recent_index & 3U] = (Context){now, interval, cnt, epoch};
    ++recent_index;
    ++fsk_edge_trace.irqs;
    if (cnt > fsk_edge_trace.latency_cnt_max) fsk_edge_trace.latency_cnt_max = cnt;
    if (have_edge) {
        /* Also label the first adjacent interval after a delayed ISR: its
           left timestamp may already be late even if the epoch is unchanged. */
        if (epoch != previous_epoch || cnt > 100 || previous_cnt > 100)
            ++fsk_edge_trace.crossed_blackout;
        else {
            ++fsk_edge_trace.adjacent_visible;
            if (interval < fsk_edge_trace.interval_min) fsk_edge_trace.interval_min = interval;
            if (interval > fsk_edge_trace.interval_max) fsk_edge_trace.interval_max = interval;
            if (interval < 950) ++fsk_edge_trace.short_visible;
            if (interval > 1200) ++fsk_edge_trace.long_visible;
            if ((interval < 950 || interval > 1200) && fsk_edge_trace.saved < 32) {
                volatile EdgeRecord *p = &fsk_edge_trace.anomalies[fsk_edge_trace.saved];
                p->cycle=now; p->interval=interval; p->cnt=cnt; p->arr=TIM2->ARR;
                p->gpio=GPIOC->IDR; p->blackout_epoch=epoch;
                p->dma_isr=DMA1->ISR; p->remaining=DMA1_Channel2->CNDTR;
                for (unsigned i=0; i<4; ++i)
                    fsk_edge_trace.contexts[fsk_edge_trace.saved][i]=recent[(recent_index+i)&3U];
                ++fsk_edge_trace.saved;
            }
        }
    }
    previous_cycle=now; previous_epoch=epoch; previous_cnt=cnt; have_edge=1;
}

void FskEdge_Finish(void)
{
    EXTI->IMR1 &= ~1U;
    HAL_NVIC_DisableIRQ(EXTI0_IRQn);
    fsk_edge_trace.ended_ms = HAL_GetTick();
    __DMB();
    fsk_edge_trace.finished = 1;
}
