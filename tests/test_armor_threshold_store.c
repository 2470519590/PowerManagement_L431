#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <sys/mman.h>
#include "../Application/Referee/app_armor_threshold_store.c"

static int fail_after = -1;
static unsigned programs, erases;
HAL_StatusTypeDef HAL_FLASH_Unlock(void) { return HAL_OK; }
HAL_StatusTypeDef HAL_FLASH_Lock(void) { return HAL_OK; }
HAL_StatusTypeDef BSP_Flash_ErasePage(uint32_t page)
{
  assert(page == 126 || page == 127);
  memset((void *)(uintptr_t)(FLASH_BASE + page * STORE_PAGE_SIZE), 0xFF, STORE_PAGE_SIZE);
  erases++; return HAL_OK;
}
HAL_StatusTypeDef BSP_Flash_ProgramDoubleWord(uint32_t address, uint64_t value)
{
  if (fail_after == 0) return HAL_ERROR;
  if (fail_after > 0) fail_after--;
  uint64_t *dst = (uint64_t *)(uintptr_t)address;
  assert(*dst == UINT64_MAX && address % 8 == 0);
  *dst = value; programs++; return HAL_OK;
}
int main(void)
{
  void *memory = mmap((void *)STORE_BASE, STORE_PAGE_SIZE * 2, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  assert(memory == (void *)STORE_BASE);
  memset(memory, 0xFF, STORE_PAGE_SIZE * 2);
  uint32_t values[4][2], loaded[4][2];
  for (unsigned i = 0; i < 4; i++) { values[i][0] = 700000; values[i][1] = 1000000; }
  assert(!APP_ArmorThresholdStore_Load(loaded));
  assert(APP_ArmorThresholdStore_Save(values));
  assert(APP_ArmorThresholdStore_Load(loaded) && !memcmp(values, loaded, sizeof(values)));
  unsigned before = programs;
  assert(APP_ArmorThresholdStore_Save(values) && before == programs);
  /* Fail at every doubleword, including before the commit marker. */
  for (unsigned cut = 0; cut < 8; cut++) {
    values[0][0]++; fail_after = cut;
    assert(!APP_ArmorThresholdStore_Save(values)); fail_after = -1;
    assert(APP_ArmorThresholdStore_Load(loaded) && loaded[0][0] == 700000);
  }
  /* Cross both pages repeatedly, then verify recovery after a torn GC write. */
  for (unsigned i = 0; i < 100; i++) {
    values[0][0]++; assert(APP_ArmorThresholdStore_Save(values));
    assert(APP_ArmorThresholdStore_Load(loaded) && !memcmp(values, loaded, sizeof(values)));
  }
  assert(erases >= 3);
  const ThresholdRecord *latest = Latest();
  uint32_t previous = latest->values[0][0];
  values[0][0]++; fail_after = 7;
  assert(!APP_ArmorThresholdStore_Save(values)); fail_after = -1;
  assert(APP_ArmorThresholdStore_Load(loaded) && loaded[0][0] == previous);
  assert(APP_ArmorThresholdStore_Save(values));
  assert(APP_ArmorThresholdStore_Load(loaded) && loaded[0][0] == previous + 1);
  assert(munmap(memory, STORE_PAGE_SIZE * 2) == 0);
  puts("L431 Flash journal: readback, dedup, torn records, page rollover recovery passed");
}
