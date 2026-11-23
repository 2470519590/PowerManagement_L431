#include "app_armor_threshold_store.h"
#include "stm32l4xx_hal.h"
#include "bsp_flash.h"
#include <stddef.h>
#include <string.h>

/* Last two 2-KiB pages are excluded from the application's linker region. */
#define STORE_BASE 0x0803F000UL
#define STORE_PAGE_SIZE 2048UL
#define STORE_MAGIC 0x31524854UL
#define STORE_COMMIT 0x544852434F4D4D31ULL
typedef struct
{
  uint32_t magic, generation;
  uint32_t values[4][2];
  uint32_t crc, reserved[3];
  uint64_t commit;
} ThresholdRecord;
_Static_assert(sizeof(ThresholdRecord) == 64U, "Flash journal record alignment");

static uint32_t RecordCrc(const ThresholdRecord *r)
{
  uint32_t crc = 0xFFFFFFFFUL;
  const uint8_t *bytes = (const uint8_t *)r;
  for (unsigned i = 0; i < offsetof(ThresholdRecord, crc); i++)
  {
    crc ^= bytes[i];
    for (unsigned bit = 0; bit < 8; bit++)
      crc = (crc >> 1) ^ ((crc & 1U) ? 0xEDB88320UL : 0U);
  }
  return ~crc;
}

static uint8_t Valid(const ThresholdRecord *r)
{
  if (r->magic != STORE_MAGIC || r->commit != STORE_COMMIT || r->crc != RecordCrc(r)) return 0U;
  for (unsigned i = 0; i < 4; i++)
    if (r->values[i][0] < 1000U || r->values[i][1] > 67108864UL ||
        r->values[i][0] > r->values[i][1]) return 0U;
  return 1U;
}

static const ThresholdRecord *Latest(void)
{
  const ThresholdRecord *latest = NULL;
  for (uint32_t address = STORE_BASE; address < STORE_BASE + 2U * STORE_PAGE_SIZE;
       address += sizeof(ThresholdRecord))
  {
    const ThresholdRecord *r = (const ThresholdRecord *)(uintptr_t)address;
    if (Valid(r) && (latest == NULL || (int32_t)(r->generation - latest->generation) > 0)) latest = r;
  }
  return latest;
}

uint8_t APP_ArmorThresholdStore_Load(uint32_t values[4][2])
{
  const ThresholdRecord *r = Latest();
  if (r == NULL) return 0U;
  memcpy(values, r->values, sizeof(r->values));
  return 1U;
}

uint8_t APP_ArmorThresholdStore_Save(const uint32_t values[4][2])
{
  const ThresholdRecord *latest = Latest();
  uint32_t page = latest == NULL ? STORE_BASE : (uint32_t)(uintptr_t)latest & ~(STORE_PAGE_SIZE - 1U);
  uint32_t address;
  uint8_t erase = 0U, ok = 1U;
  ThresholdRecord record;
  if (latest != NULL && memcmp(values, latest->values, sizeof(record.values)) == 0) return 1U;
  /* Append without erasing; if full, erase the OTHER page so a power loss
     never destroys the last committed configuration. Commit is written last. */
  for (address = page; address < page + STORE_PAGE_SIZE; address += sizeof(record))
  {
    const uint64_t *words = (const uint64_t *)(uintptr_t)address;
    unsigned i;
    for (i = 0; i < sizeof(record) / 8U && words[i] == UINT64_MAX; i++) {}
    if (i == sizeof(record) / 8U) break;
  }
  memset(&record, 0xFF, sizeof(record));
  record.magic = STORE_MAGIC;
  record.generation = latest == NULL ? 1U : latest->generation + 1U;
  memcpy(record.values, values, sizeof(record.values));
  record.crc = RecordCrc(&record);
  record.commit = STORE_COMMIT;
  if (address == page + STORE_PAGE_SIZE)
  {
    page = page == STORE_BASE ? STORE_BASE + STORE_PAGE_SIZE : STORE_BASE;
    address = page;
    erase = 1U;
  }
  if (HAL_FLASH_Unlock() != HAL_OK) return 0U;
  if (erase)
  {
    if (BSP_Flash_ErasePage((page - FLASH_BASE) / STORE_PAGE_SIZE) != HAL_OK) ok = 0U;
  }
  for (unsigned offset = 0; ok && offset < sizeof(record); offset += 8U)
  {
    uint64_t word;
    memcpy(&word, (const uint8_t *)&record + offset, sizeof(word));
    if (BSP_Flash_ProgramDoubleWord(address + offset, word) != HAL_OK) ok = 0U;
  }
  (void)HAL_FLASH_Lock();
  return ok && Valid((const ThresholdRecord *)(uintptr_t)address);
}
