#ifndef FSK_BENCH_TRACE_H
#define FSK_BENCH_TRACE_H
#include <stdint.h>
void FskTrace_Init(void);
void FskTrace_Poll(void);
void FskTrace_Finish(void);
void FskTrace_Periods(uint32_t minimum, uint32_t maximum);
void FskEdge_Init(void);
void FskEdge_Finish(void);
void FskEdge_Blackout(void);
void FskTrace_Service(uint32_t event, uint32_t started, uint32_t flags,
                      uint32_t before, uint32_t after);
#endif
