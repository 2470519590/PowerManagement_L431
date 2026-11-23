#ifndef APP_ARMOR_THRESHOLD_H
#define APP_ARMOR_THRESHOLD_H

#include "app_armor_enum.h"

#define APP_ARMOR_THRESHOLD_DEFAULT_LOW 700000UL
#define APP_ARMOR_THRESHOLD_DEFAULT_HIGH 1000000UL

/* UNKNOWN uses the high profile, as does MOVING. */
typedef enum { APP_MOTION_UNKNOWN = 0, APP_MOTION_STILL = 1, APP_MOTION_MOVING = 2 } APP_MotionState_t;
typedef struct
{
  uint32_t values[4][2]; /* NodeID order, stationary then moving. */
  uint32_t applied[4];
  APP_MotionState_t motion;
  uint8_t applied_mask;
  uint8_t failed_mask;
  uint8_t storage_status; /* 0=defaults, 1=saved, 2=save failed. */
} APP_ArmorThresholdMonitor_t;

extern APP_ArmorThresholdMonitor_t armor_threshold_monitor;
void APP_ArmorThreshold_Init(void);
/* 0=saved (not necessarily applied), 1=invalid, 2=Flash failure. */
uint8_t APP_ArmorThreshold_Configure(uint8_t node, uint8_t profile, uint32_t value);
uint8_t APP_ArmorThreshold_SetMotion(uint8_t motion, uint32_t now);
void APP_ArmorThreshold_Task(uint32_t now);
void APP_ArmorThreshold_OnAck(uint8_t node, const uint8_t data[8]);
void APP_ArmorThreshold_Invalidate(uint8_t node);

#endif
