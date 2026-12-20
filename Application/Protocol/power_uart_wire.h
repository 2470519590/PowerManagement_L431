#pragma once
#include <stdint.h>
#include <string.h>
#include "bsp_can.h"

/* Fixed wire frame: A5 5A | ID LE16 | DLC | 8 data bytes | CRC16 CCITT-FALSE LE. */
#define POWER_UART_FRAME_SIZE 15U
typedef struct { uint8_t bytes[POWER_UART_FRAME_SIZE]; uint8_t used; } PowerUartRx;

static inline uint16_t PowerUart_Crc(const uint8_t *p, unsigned n)
{
    uint16_t crc = 0xFFFFU;
    while (n--) {
        crc ^= (uint16_t)*p++ << 8U;
        for (unsigned bit = 0; bit < 8U; ++bit)
            crc = (uint16_t)((crc << 1U) ^ ((crc & 0x8000U) ? 0x1021U : 0U));
    }
    return crc;
}

static inline void PowerUart_Encode(uint8_t *b, uint16_t id, const uint8_t *data, uint8_t len)
{
    b[0] = 0xA5U; b[1] = 0x5AU; b[2] = (uint8_t)id; b[3] = (uint8_t)(id >> 8U); b[4] = len;
    memset(b + 5, 0, 8);
    if (len) memcpy(b + 5, data, len);
    uint16_t crc = PowerUart_Crc(b + 2, 11);
    b[13] = (uint8_t)crc; b[14] = (uint8_t)(crc >> 8U);
}

static inline uint8_t PowerUart_Feed(PowerUartRx *rx, uint8_t byte, BSP_CanFrame_t *frame)
{
    rx->bytes[rx->used++] = byte;
    for (;;) {
        uint8_t *b = rx->bytes;
        if (b[0] == 0xA5U) {
            if (rx->used == 1U) return 0;
            if (b[1] == 0x5AU) {
                if (rx->used < POWER_UART_FRAME_SIZE) return 0;
                if (b[3] < 8U && b[4] <= 8U &&
                    PowerUart_Crc(b + 2, 11) == (uint16_t)(b[13] | (uint16_t)b[14] << 8U)) {
                    frame->standard_id = (uint16_t)(b[2] | (uint16_t)b[3] << 8U);
                    frame->dlc = b[4]; memcpy(frame->data, b + 5, 8);
                    rx->used = 0;
                    return 1;
                }
            }
        }
        if (--rx->used == 0U) return 0;
        memmove(b, b + 1, rx->used);
    }
}
