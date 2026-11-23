#ifndef APP_ARMOR_THRESHOLD_STORE_H
#define APP_ARMOR_THRESHOLD_STORE_H
#include <stdint.h>
uint8_t APP_ArmorThresholdStore_Load(uint32_t values[4][2]);
uint8_t APP_ArmorThresholdStore_Save(const uint32_t values[4][2]);
#endif
