#ifndef BSP_POWER_H
#define BSP_POWER_H

#include <stdint.h>

/* PCB AMMO is the chassis output; GIMBAL is the non-chassis output. */
void BSP_Power_ChassisSet(uint8_t enabled);
void BSP_Power_OtherSet(uint8_t enabled);
void BSP_Power_Init(void);
/* Legacy board labels, kept for source compatibility. */
void BSP_Power_AmmoOn(void);
void BSP_Power_AmmoOff(void);
void BSP_Power_GimbalOn(void);
void BSP_Power_GimbalOff(void);

#endif /* BSP_POWER_H */
