#ifndef BSP_FLASH_H
#define BSP_FLASH_H
#include "stm32l4xx_hal.h"

/* Caller unlocks/locks Flash. Single-bank operations keep FSK DMA serviced. */
HAL_StatusTypeDef BSP_Flash_ErasePage(uint32_t page);
HAL_StatusTypeDef BSP_Flash_ProgramDoubleWord(uint32_t address, uint64_t value);
#endif
