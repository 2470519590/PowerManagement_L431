#ifndef POWER_FSK_H
#define POWER_FSK_H
#include <stdint.h>
#define POWER_FSK_BAUD 4800U
#define POWER_FSK_QUEUE_SIZE 256U

typedef struct {
  uint8_t bytes[POWER_FSK_QUEUE_SIZE];
  volatile uint16_t head;
  volatile uint16_t tail;
  uint32_t phase;
  uint32_t symbol_left;
  uint32_t symbol_fraction;
  uint16_t frequency;
  uint8_t byte;
  uint8_t bit;
  uint32_t timer_hz;
} PowerFsk_t;

void PowerFsk_Init(PowerFsk_t *s, uint32_t timer_hz);
uint8_t PowerFsk_Write(PowerFsk_t *s, const uint8_t *data, uint16_t length);
uint32_t PowerFsk_NextPeriod(PowerFsk_t *s);
#endif
