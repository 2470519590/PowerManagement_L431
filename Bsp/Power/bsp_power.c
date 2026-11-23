#include "bsp_power.h"
#include "main.h"

void BSP_Power_Init(void)
{
  BSP_Power_ChassisSet(0U);
  BSP_Power_OtherSet(0U);
  HAL_GPIO_WritePin(INT_CHASSIS_GPIO_Port, INT_CHASSIS_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(INT_MINI_PC_GPIO_Port, INT_MINI_PC_Pin, GPIO_PIN_SET);
}

void BSP_Power_ChassisSet(uint8_t enabled)
{
  /* PCB AMMO/PC6 actually supplies the chassis. Both MOS gates are active-low. */
  HAL_GPIO_WritePin(INT_AMMO_GPIO_Port, INT_AMMO_Pin,
                    enabled ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

void BSP_Power_OtherSet(uint8_t enabled)
{
  HAL_GPIO_WritePin(INT_GIMBAL_GPIO_Port, INT_GIMBAL_Pin,
                    enabled ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

void BSP_Power_AmmoOn(void) { BSP_Power_ChassisSet(1U); }
void BSP_Power_AmmoOff(void) { BSP_Power_ChassisSet(0U); }
void BSP_Power_GimbalOn(void) { BSP_Power_OtherSet(1U); }
void BSP_Power_GimbalOff(void) { BSP_Power_OtherSet(0U); }
