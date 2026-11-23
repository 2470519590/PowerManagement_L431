#ifndef BENCH_PAYLOAD_H
#define BENCH_PAYLOAD_H
#include <stdint.h>
/* Keep the business payload lengths and field ranges. No extra wire bytes. */
static inline uint8_t BenchPayload(uint8_t command, uint32_t index, uint8_t data[4])
{
  if (command == 1U) {
    data[0] = (uint8_t)(1U | ((index & 1U) << 2U) | (((index >> 1U) & 1U) << 3U) |
                        ((index % 3U) << 4U) | (((index / 3U) % 3U) << 6U));
    data[1] = (uint8_t)(index & 3U);
    return 2U;
  }
  if (command == 2U || command == 3U) {
    uint16_t voltage = (uint16_t)(11000U + index % 1000U);
    uint16_t current = (uint16_t)((index * (command == 2U ? 37U : 53U)) % 5000U);
    data[0] = (uint8_t)voltage; data[1] = (uint8_t)(voltage >> 8U);
    data[2] = (uint8_t)current; data[3] = (uint8_t)(current >> 8U);
    return 4U;
  }
  data[0] = (uint8_t)(28U + index % 40U);
  data[1] = 20U;
  data[2] = (uint8_t)(index % 21U);
  return 3U;
}
#endif
