#ifndef APP_POWER_LINK_H
#define APP_POWER_LINK_H
#include <stdint.h>
typedef struct {
  uint32_t frames;
  uint32_t digital_queue_full;
  uint32_t fsk_queue_full;
  uint32_t deadline_late;
} APP_PowerLinkDiagnostics_t;
extern volatile APP_PowerLinkDiagnostics_t power_telemetry_diagnostics;
void APP_PowerLink_Init(void);
void APP_PowerLink_Task(void);
#endif
