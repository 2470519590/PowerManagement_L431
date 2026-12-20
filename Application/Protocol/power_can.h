#ifndef POWER_CAN_H
#define POWER_CAN_H
#include <stdint.h>
#include "bsp_can.h"

#define POWER_CAN_PING 0x300U
#define POWER_CAN_PONG 0x301U
#define POWER_CAN_BOOT_ANNOUNCE 0x30FU
#define POWER_CAN_FAULT_QUERY 0x310U
#define POWER_CAN_FAULT_REPLY 0x311U
#define POWER_CAN_PARAM_READ 0x320U
#define POWER_CAN_PARAM_REPLY 0x321U
#define POWER_CAN_PARAM_WRITE 0x322U
#define POWER_CAN_PARAM_ACK 0x323U
#define POWER_CAN_STATUS_QUERY 0x330U
#define POWER_CAN_STATUS_REPLY 0x331U
#define POWER_CAN_CHASSIS_QUERY 0x332U
#define POWER_CAN_CHASSIS_REPLY 0x333U
#define POWER_CAN_OTHER_QUERY 0x334U
#define POWER_CAN_OTHER_REPLY 0x335U
#define POWER_CAN_ENERGY_QUERY 0x336U
#define POWER_CAN_ENERGY_REPLY 0x337U
#define POWER_CAN_ROBOT_SET 0x338U
#define POWER_CAN_ROBOT_ACK 0x339U

typedef struct {
  uint32_t requests, replies, tx_failed, bad_format;
  uint32_t last_master_tick;
  uint8_t can_ready, robot_state;
} PowerCanDiagnostics_t;
extern volatile PowerCanDiagnostics_t power_can_diagnostics;

void APP_PowerProtocol_Init(void);
void APP_PowerCan_Init(void);
void APP_PowerCan_Task(void);
/* Pure dispatch boundary used by task and host tests; 1 means a reply exists. */
uint8_t APP_PowerCan_Handle(const BSP_CanFrame_t *request, BSP_CanFrame_t *reply);
uint8_t APP_PowerCan_GetRobotState(void);
void APP_PowerCan_GetStatus(uint8_t data[2]);
#endif
