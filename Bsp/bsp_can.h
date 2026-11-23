#ifndef BSP_CAN_H
#define BSP_CAN_H

#include <stdint.h>

typedef struct
{
  uint16_t standard_id;
  uint8_t dlc;
  uint8_t data[8];
} BSP_CanFrame_t;

typedef struct
{
  volatile uint32_t rx_count;
  volatile uint32_t rx_drop_count;
  volatile uint32_t tx_count;
  volatile uint32_t tx_error_count;
  volatile uint32_t error_count;
  volatile uint32_t last_error_code;
  volatile uint32_t bus_off_count;
  volatile uint32_t recovery_count;
  volatile uint8_t ready;
  volatile uint32_t tx_arbitration_lost_count;
  volatile uint32_t tx_arbitration_retry_count;
  volatile uint32_t tx_bus_error_count;
  volatile uint32_t tx_pending_poll_count;
} BSP_CanDiagnostics_t;

extern BSP_CanDiagnostics_t bsp_can_diagnostics;


uint8_t BSP_Can_Init(void);
void BSP_Can_Task(void);
uint8_t BSP_Can_Read(BSP_CanFrame_t *frame);
/* 历史同步接口。正式电管使用下面的单帧异步接口。 */
uint8_t BSP_Can_Send(uint16_t standard_id, const uint8_t *data, uint8_t dlc);
#define BSP_CAN_TX_IDLE 0U
#define BSP_CAN_TX_PENDING 1U
#define BSP_CAN_TX_OK 2U
#define BSP_CAN_TX_FAILED 3U
/* Start复制data，成功提交返回1；仅允许一个在途逻辑帧。
 * Poll每次只检查一次，PENDING时立即返回；ALST重发共享首次提交起5ms预算。
 * 必须持续Poll到OK/FAILED后才能提交下一帧。均由主循环调用。 */
uint8_t BSP_Can_SendStart(uint16_t standard_id,const uint8_t *data,uint8_t dlc);
uint8_t BSP_Can_SendPoll(void);
uint8_t BSP_Can_GetHealth(void);

#endif /* BSP_CAN_H */
