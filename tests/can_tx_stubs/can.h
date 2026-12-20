#ifndef CAN_TX_TEST_H
#define CAN_TX_TEST_H
#include <stdint.h>
typedef struct { volatile uint32_t TSR, ESR, MSR; } CAN_TypeDef;
typedef struct { CAN_TypeDef *Instance; } CAN_HandleTypeDef;
extern CAN_HandleTypeDef hcan1;
#define CAN1 (hcan1.Instance)
typedef struct { uint32_t StdId, IDE, RTR, DLC, TransmitGlobalTime; } CAN_TxHeaderTypeDef;
typedef struct { uint32_t StdId, IDE, RTR, DLC; } CAN_RxHeaderTypeDef;
typedef struct {
 uint32_t FilterBank,FilterMode,FilterScale,FilterIdHigh,FilterIdLow;
 uint32_t FilterMaskIdHigh,FilterMaskIdLow,FilterFIFOAssignment,FilterActivation,SlaveStartFilterBank;
} CAN_FilterTypeDef;
#define CAN_TSR_ABRQ0 (1U<<7)
#define CAN_TSR_ABRQ1 (1U<<15)
#define CAN_TSR_ABRQ2 (1U<<23)
#define CAN_ESR_EWGF 1U
#define CAN_ESR_EPVF 2U
#define CAN_ESR_BOFF 4U
#define CAN_TX_MAILBOX0 1U
#define CAN_TX_MAILBOX1 2U
#define CAN_TX_MAILBOX2 4U
#define CAN_ID_STD 0U
#define CAN_RTR_DATA 0U
#define DISABLE 0U
#define ENABLE 1U
#define HAL_OK 0U
#define HAL_CAN_ERROR_ACK 0x20U
#define HAL_CAN_ERROR_RX_FOV0 0x200U
#define HAL_CAN_ERROR_TX_ALST0 0x800U
#define HAL_CAN_ERROR_TX_TERR0 0x1000U
#define HAL_CAN_ERROR_TX_ALST1 0x2000U
#define HAL_CAN_ERROR_TX_TERR1 0x4000U
#define HAL_CAN_ERROR_TX_ALST2 0x8000U
#define HAL_CAN_ERROR_TX_TERR2 0x10000U
#define CAN_IT_RX_FIFO0_MSG_PENDING 1U
#define CAN_IT_ERROR_WARNING 2U
#define CAN_IT_ERROR_PASSIVE 4U
#define CAN_IT_BUSOFF 8U
#define CAN_IT_LAST_ERROR_CODE 16U
#define CAN_IT_TX_MAILBOX_EMPTY 32U
#define CAN_IT_RX_FIFO0_OVERRUN 64U
#define CAN_IT_ERROR 128U
#define CAN_FILTERMODE_IDMASK 0U
#define CAN_FILTERSCALE_32BIT 0U
#define CAN_FILTER_FIFO0 0U
#define CAN_RX_FIFO0 0U
#define CAN1_RX0_IRQn 0U
#define CAN1_SCE_IRQn 1U
#define CAN1_TX_IRQn 2U
uint32_t HAL_GetTick(void);
uint32_t HAL_CAN_AddTxMessage(CAN_HandleTypeDef*,CAN_TxHeaderTypeDef*,uint8_t*,uint32_t*);
uint32_t HAL_CAN_GetError(CAN_HandleTypeDef*);
uint32_t HAL_CAN_ResetError(CAN_HandleTypeDef*);
uint32_t HAL_CAN_Start(CAN_HandleTypeDef*);
uint32_t HAL_CAN_ActivateNotification(CAN_HandleTypeDef*,uint32_t);
uint32_t HAL_CAN_ConfigFilter(CAN_HandleTypeDef*,CAN_FilterTypeDef*);
uint32_t HAL_CAN_GetRxMessage(CAN_HandleTypeDef*,uint32_t,CAN_RxHeaderTypeDef*,uint8_t*);
static inline uint32_t __get_PRIMASK(void){return 0;}
static inline void __disable_irq(void){}
static inline void __set_PRIMASK(uint32_t p){(void)p;}
static inline void HAL_NVIC_SetPriority(uint32_t a,uint32_t b,uint32_t c){(void)a;(void)b;(void)c;}
static inline void HAL_NVIC_EnableIRQ(uint32_t a){(void)a;}
#endif
