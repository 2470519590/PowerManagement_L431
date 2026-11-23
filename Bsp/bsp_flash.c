#include "bsp_flash.h"
#include "bsp_power_link.h"

#define RAM_CODE __attribute__((section(".RamFunc"), noinline))

/* IRQ vectors and most handlers live in the busy bank. Do not enter them
   until BSY clears: service the RAM-only FSK path directly instead. */
static RAM_CODE HAL_StatusTypeDef Wait(void)
{
  while ((FLASH->SR & FLASH_SR_BSY) != 0U) BSP_PowerLink_Service();
  uint32_t status = FLASH->SR;
  FLASH->SR = status & (FLASH_FLAG_SR_ERRORS | FLASH_SR_EOP);
  return (status & FLASH_FLAG_SR_ERRORS) ? HAL_ERROR : HAL_OK;
}

static uint32_t DisableDataCache(void)
{
  uint32_t enabled = FLASH->ACR & FLASH_ACR_DCEN;
  __HAL_FLASH_DATA_CACHE_DISABLE();
  return enabled;
}

static void RestoreCaches(uint32_t data_enabled)
{
  uint32_t instruction_enabled = FLASH->ACR & FLASH_ACR_ICEN;
  __HAL_FLASH_INSTRUCTION_CACHE_DISABLE();
  __HAL_FLASH_INSTRUCTION_CACHE_RESET();
  __HAL_FLASH_DATA_CACHE_RESET();
  if (instruction_enabled) __HAL_FLASH_INSTRUCTION_CACHE_ENABLE();
  if (data_enabled) __HAL_FLASH_DATA_CACHE_ENABLE();
}

static RAM_CODE HAL_StatusTypeDef Erase(uint32_t page)
{
  uint32_t mask = __get_PRIMASK();
  __disable_irq();
  HAL_StatusTypeDef result = Wait();
  if (result == HAL_OK) {
    MODIFY_REG(FLASH->CR, FLASH_CR_PNB, page << FLASH_CR_PNB_Pos);
    SET_BIT(FLASH->CR, FLASH_CR_PER);
    SET_BIT(FLASH->CR, FLASH_CR_STRT);
    result = Wait();
    CLEAR_BIT(FLASH->CR, FLASH_CR_PER);
  }
  __set_PRIMASK(mask);
  return result;
}

static RAM_CODE HAL_StatusTypeDef Program(uint32_t address, uint64_t value)
{
  uint32_t mask = __get_PRIMASK();
  __disable_irq();
  HAL_StatusTypeDef result = Wait();
  if (result == HAL_OK) {
    SET_BIT(FLASH->CR, FLASH_CR_PG);
    *(volatile uint32_t *)(uintptr_t)address = (uint32_t)value;
    __ISB();
    *(volatile uint32_t *)(uintptr_t)(address + 4U) = (uint32_t)(value >> 32U);
    result = Wait();
    CLEAR_BIT(FLASH->CR, FLASH_CR_PG);
  }
  __set_PRIMASK(mask);
  return result;
}

HAL_StatusTypeDef BSP_Flash_ErasePage(uint32_t page)
{
  uint32_t cache = DisableDataCache();
  HAL_StatusTypeDef result = Erase(page);
  RestoreCaches(cache);
  return result;
}

HAL_StatusTypeDef BSP_Flash_ProgramDoubleWord(uint32_t address, uint64_t value)
{
  uint32_t cache = DisableDataCache();
  HAL_StatusTypeDef result = Program(address, value);
  RestoreCaches(cache);
  return result;
}
