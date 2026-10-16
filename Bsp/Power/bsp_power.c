#include "bsp_power.h"
#include "main.h"

void BSP_Power_Init(void)
{
  HAL_GPIO_WritePin(INT_CHASSIS_GPIO_Port, INT_CHASSIS_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(INT_GIMBAL_GPIO_Port, INT_GIMBAL_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(INT_MINI_PC_GPIO_Port, INT_MINI_PC_Pin, GPIO_PIN_SET);
}

void BSP_Power_AmmoOn(void)
{
  /* PCB control polarity is active-low. */
  HAL_GPIO_WritePin(INT_AMMO_GPIO_Port, INT_AMMO_Pin, GPIO_PIN_RESET);
}

void BSP_Power_AmmoOff(void)
{
  /* PCB control polarity is active-low. */
  HAL_GPIO_WritePin(INT_AMMO_GPIO_Port, INT_AMMO_Pin, GPIO_PIN_SET);
}

void BSP_Power_GimbalOn(void)
{
  /* The legacy GIMBAL MOS gate is active-low. */
  HAL_GPIO_WritePin(INT_GIMBAL_GPIO_Port, INT_GIMBAL_Pin, GPIO_PIN_RESET);
}

void BSP_Power_GimbalOff(void)
{
  HAL_GPIO_WritePin(INT_GIMBAL_GPIO_Port, INT_GIMBAL_Pin, GPIO_PIN_SET);
}
