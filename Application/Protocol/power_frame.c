#include "power_frame.h"

uint8_t PowerFrame_Encode(uint8_t *out, uint8_t sequence, uint8_t command,
                          const uint8_t *data, uint8_t length)
{
  uint8_t crc8 = 0U, i, bit;
  uint16_t crc16 = 0xFFFFU;

  out[0] = 0x5AU; out[1] = 0x5AU;
  out[2] = length; out[3] = 0U; out[4] = sequence;
  for (i = 0U; i < 5U; ++i) {
    crc8 ^= out[i];
    for (bit = 0U; bit < 8U; ++bit)
      crc8 = (crc8 & 1U) ? (uint8_t)((crc8 >> 1U) ^ 0x8CU) : (uint8_t)(crc8 >> 1U);
  }
  out[5] = crc8;
  out[6] = command;
  for (i = 0U; i < length; ++i) out[7U + i] = data[i];
  for (i = 0U; i < (uint8_t)(7U + length); ++i) {
    crc16 ^= out[i];
    for (bit = 0U; bit < 8U; ++bit)
      crc16 = (crc16 & 1U) ? (uint16_t)((crc16 >> 1U) ^ 0xA001U) : (uint16_t)(crc16 >> 1U);
  }
  out[7U + length] = (uint8_t)crc16;
  out[8U + length] = (uint8_t)(crc16 >> 8U);
  return (uint8_t)(9U + length);
}
