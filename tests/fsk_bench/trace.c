#include "stm32l4xx_hal.h"
#include "trace.h"
#include "bsp_power_link.h"

typedef struct {
    uint32_t cycle, event, flags, remaining_before, remaining_after, duration;
    uint32_t timer_cnt, timer_arr, level_dma_remaining;
} ServiceEvent;
typedef struct { uint32_t cycle, level, interval, max_poll_gap; } EdgeEvent;
/* Read only after the measurement has ended. No output restart, filtering,
   interrupt masking or counter reset is performed by this observer. */
volatile struct {
    uint32_t version, services, service_max, generation_max, commit_max;
    uint32_t anomalies, saved, edge_polls, edges, short_intervals, long_intervals;
    uint32_t poll_gap_max, interval_min, interval_max, short_saved;
    ServiceEvent events[32];
    EdgeEvent short_edges[32];
    uint32_t finished, started_ms, ended_ms;
    BSP_PowerLinkDiagnostics_t before, after;
    uint32_t generated, period_min, period_max;
} fsk_trace;
static uint32_t previous_poll, previous_edge, level, gap_since_edge;

void FskTrace_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    fsk_trace.version = 2;
    fsk_trace.period_min = UINT32_MAX;
    fsk_trace.started_ms = HAL_GetTick();
    fsk_trace.before = power_link_diagnostics;
    fsk_trace.interval_min = UINT32_MAX;
    previous_poll = previous_edge = DWT->CYCCNT;
    level = GPIOC->IDR & 1U;
#ifdef POWER_LINK_EDGE_TRACE
    FskEdge_Init();
#endif
}

__attribute__((section(".RamFunc"), noinline))
void FskTrace_Periods(uint32_t minimum, uint32_t maximum)
{
    if (!fsk_trace.version || fsk_trace.finished) return;
    fsk_trace.generated += 256;
    if (minimum < fsk_trace.period_min) fsk_trace.period_min = minimum;
    if (maximum > fsk_trace.period_max) fsk_trace.period_max = maximum;
}

__attribute__((section(".RamFunc"), noinline))
void FskTrace_Service(uint32_t event, uint32_t started, uint32_t flags,
                      uint32_t before, uint32_t after)
{
    if (!fsk_trace.version || fsk_trace.finished) return;
    uint32_t duration = DWT->CYCCNT - started;
    if (event == 0) {
        ++fsk_trace.services;
        if (duration > fsk_trace.service_max) fsk_trace.service_max = duration;
    } else if (event == 1) {
        if (duration > fsk_trace.generation_max) fsk_trace.generation_max = duration;
    } else if (event == 2) {
        if (duration > fsk_trace.commit_max) fsk_trace.commit_max = duration;
    } else {
        ++fsk_trace.anomalies;
        if (fsk_trace.saved < 32) {
            volatile ServiceEvent *p = &fsk_trace.events[fsk_trace.saved];
            p->cycle = DWT->CYCCNT;
            p->event = event; p->flags = flags;
            p->remaining_before = before; p->remaining_after = after;
            p->duration = duration;
            p->timer_cnt = TIM2->CNT; p->timer_arr = TIM2->ARR;
            p->level_dma_remaining = DMA1_Channel5->CNDTR;
            __DMB();
            ++fsk_trace.saved;
        }
    }
}

void FskTrace_Poll(void)
{
    uint32_t now = DWT->CYCCNT;
    uint32_t current = GPIOC->IDR & 1U;
    uint32_t gap = now - previous_poll;
    previous_poll = now;
    ++fsk_trace.edge_polls;
    if (gap > fsk_trace.poll_gap_max) fsk_trace.poll_gap_max = gap;
    if (gap > gap_since_edge) gap_since_edge = gap;
    if (current != level) {
        uint32_t interval = now - previous_edge;
        previous_edge = now; level = current;
        ++fsk_trace.edges;
        if (interval < fsk_trace.interval_min) fsk_trace.interval_min = interval;
        if (interval > fsk_trace.interval_max) fsk_trace.interval_max = interval;
        /* Expected half-period ~533 cycles at 32 MHz. These bounds only
           classify observations; every level transition remains counted. */
        if (interval < 400) {
            ++fsk_trace.short_intervals;
            if (fsk_trace.short_saved < 32) {
                volatile EdgeEvent *p = &fsk_trace.short_edges[fsk_trace.short_saved];
                p->cycle=now; p->level=current;
                p->interval=interval; p->max_poll_gap=gap_since_edge;
                __DMB(); ++fsk_trace.short_saved;
            }
        }
        if (interval > 650) ++fsk_trace.long_intervals;
        gap_since_edge = 0;
    }
}

void FskTrace_Finish(void)
{
#ifdef POWER_LINK_EDGE_TRACE
    FskEdge_Finish();
#endif
    fsk_trace.after = power_link_diagnostics;
    fsk_trace.ended_ms = HAL_GetTick();
    __DMB();
    fsk_trace.finished = 1;
}
