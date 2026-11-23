#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "power_frame.h"
#include "power_fsk.h"

static uint8_t Crc8(const uint8_t *data, unsigned n)
{
  unsigned crc = 0U;
  while (n--) {
    unsigned b = *data++;
    for (unsigned bit = 0; bit < 8; ++bit, b >>= 1) {
      unsigned feedback = (crc ^ b) & 1U;
      crc >>= 1;
      if (feedback) crc ^= 0x8CU;
    }
  }
  return (uint8_t)crc;
}

static uint16_t Crc16(const uint8_t *data, unsigned n)
{
  unsigned crc = 0xFFFFU;
  while (n--) {
    unsigned b = *data++;
    for (unsigned bit = 0; bit < 8; ++bit, b >>= 1) {
      unsigned feedback = (crc ^ b) & 1U;
      crc >>= 1;
      if (feedback) crc ^= 0xA001U;
    }
  }
  return (uint16_t)crc;
}

static void Frames(void)
{
  const uint8_t check[] = "123456789";
  assert(Crc8(check, 9) == 0xA1U);
  assert(Crc16(check, 9) == 0x4B37U);
  const uint8_t data[4] = {0xCC, 0x2E, 0xD2, 0x04};
  for (unsigned length = 2; length <= 4; ++length) {
    uint8_t frame[POWER_FRAME_MAX_SIZE];
    unsigned n = PowerFrame_Encode(frame, 255, 2, data, length);
    assert(n == 9U + length);
    assert(frame[0] == 0x5A && frame[1] == 0x5A);
    assert(frame[2] == length && frame[3] == 0 && frame[4] == 255);
    assert(frame[5] == Crc8(frame, 5) && frame[6] == 2);
    assert(memcmp(frame + 7, data, length) == 0);
    assert(Crc16(frame, n) == 0);
  }
  puts("frame lengths, CRC known vectors and CRC residue: PASS");
}

/* Independent continuous-phase reference: integrate frequency up to each
   quantized UART symbol boundary, then solve the next half-cycle crossing. */
static unsigned Level(const uint8_t *bytes, unsigned length, unsigned symbol)
{
  if (symbol / 10 >= length) return 1;
  unsigned bit = symbol % 10;
  if (bit == 0) return 0;
  if (bit == 9) return 1;
  return (bytes[symbol / 10] >> (bit - 1)) & 1;
}

static void Waveform(uint32_t clock)
{
  const uint8_t bytes[] = {0x00, 0xFF, 0x55, 0xAA, 0x5A, 0x80, 0x01};
  PowerFsk_t s;
  PowerFsk_Init(&s, clock);
  assert(PowerFsk_Write(&s, bytes, sizeof(bytes)));
  uint64_t elapsed = 0;
  long double reference = 0, phase = 0;
  unsigned symbol = 0;
  for (unsigned edge = 0; edge < 12000; ++edge) {
    uint32_t ticks = PowerFsk_NextPeriod(&s);
    assert(ticks > 0);
    elapsed += ticks;
    for (;;) {
      long double boundary = (uint64_t)(symbol + 1) * clock / POWER_FSK_BAUD;
      boundary = floorl(boundary);
      long double frequency = Level(bytes, sizeof(bytes), symbol) ? 30060 : 29940;
      long double crossing = reference + (0.5L - phase) * clock / frequency;
      if (crossing <= boundary + 1e-8L) {
        long double quantized = ceill(crossing - 1e-8L);
        assert(fabsl((long double)elapsed - quantized) < 0.1L);
        phase += (quantized - reference) * frequency / clock - 0.5L;
        reference = quantized;
        if (reference >= boundary - 1e-8L) ++symbol;
        break;
      }
      phase += (boundary - reference) * frequency / clock;
      reference = boundary;
      ++symbol;
    }
  }
  assert(s.tail == s.head);
  printf("%u Hz timer: 12000 FSK edges match independent 8N1 reference: PASS\n", clock);
}

static void Queue(void)
{
  PowerFsk_t s;
  uint8_t bytes[255];
  memset(bytes, 0x55, sizeof(bytes));
  PowerFsk_Init(&s, 32000000);
  for (unsigned round = 0; round < 8; ++round) {
    assert(PowerFsk_Write(&s, bytes, sizeof(bytes)));
    uint16_t head = s.head;
    assert(!PowerFsk_Write(&s, bytes, 1));
    assert(s.head == head);
    while (s.head != s.tail || s.bit != 0)
      PowerFsk_NextPeriod(&s);
  }
  puts("FSK queue wrap, full indication and drain: PASS");
}

int main(void)
{
  Frames();
  Waveform(32000000);
  Waveform(80000000);
  Queue();
  return 0;
}
