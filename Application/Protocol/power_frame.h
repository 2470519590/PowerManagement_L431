#ifndef POWER_FRAME_H
#define POWER_FRAME_H

#include <stdint.h>

#define POWER_FRAME_MAX_SIZE 13U

/* CRC-8/MAXIM-DOW and CRC-16/MODBUS; CRC16 is transmitted low byte first. */
uint8_t PowerFrame_Encode(uint8_t *out, uint8_t sequence, uint8_t command,
                          const uint8_t *data, uint8_t length);

#endif
