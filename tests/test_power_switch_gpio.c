#include <assert.h>
#include <stdio.h>
#include "main.h"
#include "bsp_power.h"

GPIO_TypeDef test_port_b, test_port_c;
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state)
{
  if (state == GPIO_PIN_SET) port->output |= pin;
  else port->output &= ~pin;
}
int main(void)
{
  /* Start ON: the power BSP itself must explicitly close both outputs. */
  BSP_Power_Init();
  assert(test_port_c.output == INT_AMMO_Pin);
  const unsigned parked = INT_CHASSIS_Pin | INT_MINI_PC_Pin;
  assert(test_port_b.output == (parked | INT_GIMBAL_Pin));
  BSP_Power_ChassisSet(1);
  assert(test_port_c.output == 0 && test_port_b.output == (parked | INT_GIMBAL_Pin));
  BSP_Power_OtherSet(1);
  assert(test_port_b.output == parked);
  BSP_Power_ChassisSet(0);
  assert(test_port_c.output == INT_AMMO_Pin && test_port_b.output == parked);
  BSP_Power_OtherSet(0);
  assert(test_port_b.output == (parked | INT_GIMBAL_Pin));
  BSP_Power_AmmoOn(); BSP_Power_GimbalOn();
  assert(test_port_c.output == 0 && test_port_b.output == parked);
  BSP_Power_AmmoOff(); BSP_Power_GimbalOff();
  assert(test_port_c.output == INT_AMMO_Pin && test_port_b.output == (parked | INT_GIMBAL_Pin));
  puts("power GPIO routing: chassis PC6, other PB15, active-low, independent: PASS");
}
