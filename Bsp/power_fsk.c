#include "power_fsk.h"
#define RAM_CODE __attribute__((section(".RamFunc"), noinline))

void PowerFsk_Init(PowerFsk_t *s, uint32_t timer_hz)
{
  *s = (PowerFsk_t){0};
  s->timer_hz = timer_hz;
  s->frequency = 30060U;
}

uint8_t PowerFsk_Write(PowerFsk_t *s, const uint8_t *data, uint16_t length)
{
  uint16_t head = s->head;
  uint16_t free = (uint16_t)((s->tail - head - 1U) & (POWER_FSK_QUEUE_SIZE - 1U));
  if (length > free) return 0U;
  for (uint16_t i = 0U; i < length; ++i) {
    s->bytes[head] = data[i];
    head = (uint16_t)((head + 1U) & (POWER_FSK_QUEUE_SIZE - 1U));
  }
  /* Publish only after the complete frame has been copied. */
  __asm__ volatile ("" ::: "memory");
  s->head = head;
  return 1U;
}

static RAM_CODE void NextSymbol(PowerFsk_t *s)
{
  uint8_t value = 1U;
  if (s->bit == 0U && s->tail != s->head) {
    s->byte = s->bytes[s->tail];
    s->tail = (uint16_t)((s->tail + 1U) & (POWER_FSK_QUEUE_SIZE - 1U));
    s->bit = 1U;
    value = 0U;
  } else if (s->bit >= 1U && s->bit <= 8U) {
    value = (uint8_t)((s->byte >> (s->bit - 1U)) & 1U);
    ++s->bit;
  } else if (s->bit == 9U) {
    s->bit = 0U;
  }
  s->frequency = value ? 30060U : 29940U;
  s->symbol_left = s->timer_hz / POWER_FSK_BAUD;
  s->symbol_fraction += s->timer_hz % POWER_FSK_BAUD;
  if (s->symbol_fraction >= POWER_FSK_BAUD) {
    s->symbol_fraction -= POWER_FSK_BAUD;
    ++s->symbol_left;
  }
}

RAM_CODE uint32_t PowerFsk_NextPeriod(PowerFsk_t *s)
{
  uint32_t elapsed = 0U;
  const uint32_t half_cycle = s->timer_hz / 2U;
  for (;;) {
    if (s->symbol_left == 0U) NextSymbol(s);
    uint32_t ticks = (half_cycle - s->phase + s->frequency - 1U) / s->frequency;
    if (ticks <= s->symbol_left) {
      s->phase += ticks * s->frequency;
      s->phase -= half_cycle;
      s->symbol_left -= ticks;
      return elapsed + ticks;
    }
    s->phase += s->symbol_left * s->frequency;
    elapsed += s->symbol_left;
    s->symbol_left = 0U;
  }
}
