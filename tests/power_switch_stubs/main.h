#ifndef POWER_SWITCH_TEST_MAIN_H
#define POWER_SWITCH_TEST_MAIN_H
#include <stdint.h>
typedef struct { unsigned output; } GPIO_TypeDef;
typedef enum { GPIO_PIN_RESET = 0, GPIO_PIN_SET } GPIO_PinState;
extern GPIO_TypeDef test_port_b, test_port_c;
#define INT_AMMO_GPIO_Port (&test_port_c)
#define INT_AMMO_Pin (1U << 6)
#define INT_GIMBAL_GPIO_Port (&test_port_b)
#define INT_GIMBAL_Pin (1U << 15)
#define INT_CHASSIS_GPIO_Port (&test_port_b)
#define INT_CHASSIS_Pin (1U << 14)
#define INT_MINI_PC_GPIO_Port (&test_port_b)
#define INT_MINI_PC_Pin (1U << 13)
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state);
#endif
