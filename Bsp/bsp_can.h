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
  volatile uint32_t tx_timeout_count;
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
/* Start 提交到 HAL；仅允许一帧在途。bxCAN 负责仲裁和重发。
 * Poll 读取完成结果，经过 5 ms 未完成则请求取消。直到回调确认后才释放本帧。 */
uint8_t BSP_Can_SendStart(uint16_t standard_id,const uint8_t *data,uint8_t dlc);
uint8_t BSP_Can_SendPoll(void);
uint8_t BSP_Can_GetHealth(void);

#endif /* BSP_CAN_H */
