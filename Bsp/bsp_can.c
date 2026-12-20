#include "bsp_can.h"
#include "can.h"
#include <stddef.h>

#define BSP_CAN_RX_QUEUE_DEPTH 32U
#define BSP_CAN_TX_TIMEOUT_MS 5U
#define BSP_CAN_TRACE_DEPTH 32U
#define BSP_CAN_TRACE_MAGIC 0x43414E35U

static BSP_CanFrame_t can_rx_queue[BSP_CAN_RX_QUEUE_DEPTH];
static volatile uint8_t can_rx_head, can_rx_tail;
static uint8_t bus_off_seen;
static struct {
  uint32_t mailbox, started;
  uint16_t id;
  uint8_t abort_requested;
  volatile uint8_t result;
} can_tx;

BSP_CanDiagnostics_t bsp_can_diagnostics;

typedef struct {
  uint32_t ms;
  uint16_t id;
  uint8_t result;
  uint32_t esr, error;
} BSP_CanTxTrace_t;

/* 跨复位保留启动次数和最近的发送结果。 */
static __attribute__((section(".noinit"), used)) volatile struct {
  uint32_t magic, magic_inv, boot_count, tx_head;
  BSP_CanTxTrace_t tx_log[BSP_CAN_TRACE_DEPTH];
} bsp_can_trace;

static void BSP_Can_RecordTx(uint16_t id, uint8_t result, uint32_t error)
{
  uint32_t index = bsp_can_trace.tx_head % BSP_CAN_TRACE_DEPTH;
  bsp_can_trace.tx_log[index] = (BSP_CanTxTrace_t){
    .ms = HAL_GetTick(), .id = id, .result = result,
    .esr = hcan1.Instance->ESR, .error = error
  };
  bsp_can_trace.tx_head++;
}

uint8_t BSP_Can_Init(void)
{
  CAN_FilterTypeDef filter = {0};
  const uint32_t notifications = CAN_IT_TX_MAILBOX_EMPTY | CAN_IT_RX_FIFO0_MSG_PENDING |
    CAN_IT_RX_FIFO0_OVERRUN | CAN_IT_ERROR | CAN_IT_ERROR_WARNING | CAN_IT_ERROR_PASSIVE |
    CAN_IT_BUSOFF | CAN_IT_LAST_ERROR_CODE;

  if (bsp_can_trace.magic != BSP_CAN_TRACE_MAGIC ||
      bsp_can_trace.magic_inv != (uint32_t)~BSP_CAN_TRACE_MAGIC) {
    bsp_can_trace.tx_head = 0U;
    bsp_can_trace.boot_count = 0U;
    bsp_can_trace.magic = BSP_CAN_TRACE_MAGIC;
    bsp_can_trace.magic_inv = (uint32_t)~BSP_CAN_TRACE_MAGIC;
  }
  bsp_can_trace.boot_count++;
  can_rx_head = can_rx_tail = bus_off_seen = 0U;
  can_tx.result = BSP_CAN_TX_IDLE;
  bsp_can_diagnostics = (BSP_CanDiagnostics_t){0};

  filter.FilterBank = 0U;
  filter.FilterMode = CAN_FILTERMODE_IDMASK;
  filter.FilterScale = CAN_FILTERSCALE_32BIT;
  /* 只接受 0x300～0x33F 的标准数据帧。 */
  filter.FilterIdHigh = 0x300U << 5U;
  filter.FilterMaskIdHigh = 0x7C0U << 5U;
  filter.FilterMaskIdLow = 0x0006U;
  filter.FilterFIFOAssignment = CAN_FILTER_FIFO0;
  filter.FilterActivation = ENABLE;
  filter.SlaveStartFilterBank = 14U;
  if (HAL_CAN_ConfigFilter(&hcan1, &filter) != HAL_OK ||
      HAL_CAN_Start(&hcan1) != HAL_OK ||
      HAL_CAN_ActivateNotification(&hcan1, notifications) != HAL_OK) {
    bsp_can_diagnostics.last_error_code = HAL_CAN_GetError(&hcan1);
    return 0U;
  }

  bsp_can_diagnostics.ready = 1U;
  HAL_NVIC_SetPriority(CAN1_TX_IRQn, 7U, 0U);
  HAL_NVIC_SetPriority(CAN1_RX0_IRQn, 7U, 0U);
  HAL_NVIC_SetPriority(CAN1_SCE_IRQn, 7U, 0U);
  HAL_NVIC_EnableIRQ(CAN1_TX_IRQn);
  HAL_NVIC_EnableIRQ(CAN1_RX0_IRQn);
  HAL_NVIC_EnableIRQ(CAN1_SCE_IRQn);
  return 1U;
}

void BSP_Can_Task(void)
{
  if (!bsp_can_diagnostics.ready) return;
  /* ABOM 由 bxCAN 自行恢复，这里只记录状态变化。 */
  uint8_t bus_off = (hcan1.Instance->ESR & CAN_ESR_BOFF) != 0U;
  if (bus_off && !bus_off_seen) ++bsp_can_diagnostics.bus_off_count;
  if (!bus_off && bus_off_seen) ++bsp_can_diagnostics.recovery_count;
  bus_off_seen = bus_off;
}

uint8_t BSP_Can_Read(BSP_CanFrame_t *frame)
{
  if (frame == NULL) return 0U;
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  if (can_rx_head == can_rx_tail) {
    __set_PRIMASK(primask);
    return 0U;
  }
  *frame = can_rx_queue[can_rx_tail];
  can_rx_tail = (uint8_t)((can_rx_tail + 1U) % BSP_CAN_RX_QUEUE_DEPTH);
  __set_PRIMASK(primask);
  return 1U;
}

uint8_t BSP_Can_GetHealth(void)
{
  uint32_t esr = hcan1.Instance->ESR;
  return (uint8_t)(((esr & CAN_ESR_EWGF) ? 1U : 0U) |
                   ((esr & CAN_ESR_EPVF) ? 2U : 0U) |
                   ((esr & CAN_ESR_BOFF) ? 4U : 0U));
}

uint8_t BSP_Can_SendStart(uint16_t id, const uint8_t *data, uint8_t dlc)
{
  if (can_tx.result != BSP_CAN_TX_IDLE) return 0U;
  if (id > 0x7FFU || dlc > 8U || (dlc && data == NULL) ||
      !bsp_can_diagnostics.ready || (hcan1.Instance->ESR & CAN_ESR_BOFF)) {
    ++bsp_can_diagnostics.tx_error_count;
    return 0U;
  }

  CAN_TxHeaderTypeDef header = {.StdId = id, .IDE = CAN_ID_STD,
    .RTR = CAN_RTR_DATA, .DLC = dlc, .TransmitGlobalTime = DISABLE};
  /* HAL 即使在 DLC=0 时也会读满八字节。 */
  uint8_t payload[8] = {0};
  for (uint8_t i = 0U; i < dlc; ++i) payload[i] = data[i];

  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  can_tx.id = id;
  can_tx.started = HAL_GetTick();
  can_tx.abort_requested = 0U;
  if (HAL_CAN_AddTxMessage(&hcan1, &header, payload, &can_tx.mailbox) != HAL_OK) {
    uint32_t error = HAL_CAN_GetError(&hcan1);
    bsp_can_diagnostics.last_error_code = error;
    ++bsp_can_diagnostics.tx_error_count;
    BSP_Can_RecordTx(id, BSP_CAN_TX_FAILED, error);
    (void)HAL_CAN_ResetError(&hcan1);
    __set_PRIMASK(primask);
    return 0U;
  }
  /* 先登记邮箱，再允许 HAL 完成回调进入。 */
  can_tx.result = BSP_CAN_TX_PENDING;
  __set_PRIMASK(primask);
  return 1U;
}

uint8_t BSP_Can_SendPoll(void)
{
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  uint8_t result = can_tx.result;
  if (result == BSP_CAN_TX_PENDING && !can_tx.abort_requested &&
      ((uint32_t)(HAL_GetTick() - can_tx.started) >= BSP_CAN_TX_TIMEOUT_MS ||
       (hcan1.Instance->ESR & CAN_ESR_BOFF))) {
    static const uint32_t abort_bit[] = {CAN_TSR_ABRQ0, CAN_TSR_ABRQ1, CAN_TSR_ABRQ2};
    unsigned index = (can_tx.mailbox == CAN_TX_MAILBOX0) ? 0U :
                     (can_tx.mailbox == CAN_TX_MAILBOX1) ? 1U : 2U;
    can_tx.abort_requested = 1U;
    if ((uint32_t)(HAL_GetTick() - can_tx.started) >= BSP_CAN_TX_TIMEOUT_MS)
      ++bsp_can_diagnostics.tx_timeout_count;
    /* 只写 ABRQ，避免读改写误清同一 TSR 中的 W1C 完成位。 */
    hcan1.Instance->TSR = abort_bit[index];
  } else if (result == BSP_CAN_TX_OK || result == BSP_CAN_TX_FAILED) {
    can_tx.result = BSP_CAN_TX_IDLE;
  }
  __set_PRIMASK(primask);
  return result;
}

/* 兼容未启用的历史模块。正式电管使用 Start/Poll。 */
uint8_t BSP_Can_Send(uint16_t id, const uint8_t *data, uint8_t dlc)
{
  if (!BSP_Can_SendStart(id, data, dlc)) return 0U;
  uint8_t result;
  do { result = BSP_Can_SendPoll(); } while (result == BSP_CAN_TX_PENDING);
  return result == BSP_CAN_TX_OK;
}

void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan)
{
  CAN_RxHeaderTypeDef header;
  BSP_CanFrame_t frame;
  if (hcan != &hcan1 ||
      HAL_CAN_GetRxMessage(hcan, CAN_RX_FIFO0, &header, frame.data) != HAL_OK) return;
  if (header.IDE != CAN_ID_STD || header.RTR != CAN_RTR_DATA || header.DLC > 8U) return;

  frame.standard_id = (uint16_t)header.StdId;
  frame.dlc = (uint8_t)header.DLC;
  uint8_t next_head = (uint8_t)((can_rx_head + 1U) % BSP_CAN_RX_QUEUE_DEPTH);
  if (next_head == can_rx_tail) {
    ++bsp_can_diagnostics.rx_drop_count;
    return;
  }
  can_rx_queue[can_rx_head] = frame;
  can_rx_head = next_head;
  ++bsp_can_diagnostics.rx_count;
}

static void BSP_Can_TxComplete(CAN_HandleTypeDef *hcan, uint32_t mailbox,
                              uint8_t result, uint32_t error)
{
  if (hcan != &hcan1 || can_tx.result != BSP_CAN_TX_PENDING || can_tx.mailbox != mailbox) return;
  if (result == BSP_CAN_TX_OK) ++bsp_can_diagnostics.tx_count;
  else ++bsp_can_diagnostics.tx_error_count;
  BSP_Can_RecordTx(can_tx.id, result, error);
  can_tx.result = result;
}

void HAL_CAN_TxMailbox0CompleteCallback(CAN_HandleTypeDef *hcan)
{ BSP_Can_TxComplete(hcan, CAN_TX_MAILBOX0, BSP_CAN_TX_OK, 0U); }
void HAL_CAN_TxMailbox1CompleteCallback(CAN_HandleTypeDef *hcan)
{ BSP_Can_TxComplete(hcan, CAN_TX_MAILBOX1, BSP_CAN_TX_OK, 0U); }
void HAL_CAN_TxMailbox2CompleteCallback(CAN_HandleTypeDef *hcan)
{ BSP_Can_TxComplete(hcan, CAN_TX_MAILBOX2, BSP_CAN_TX_OK, 0U); }
void HAL_CAN_TxMailbox0AbortCallback(CAN_HandleTypeDef *hcan)
{ BSP_Can_TxComplete(hcan, CAN_TX_MAILBOX0, BSP_CAN_TX_FAILED, 0U); }
void HAL_CAN_TxMailbox1AbortCallback(CAN_HandleTypeDef *hcan)
{ BSP_Can_TxComplete(hcan, CAN_TX_MAILBOX1, BSP_CAN_TX_FAILED, 0U); }
void HAL_CAN_TxMailbox2AbortCallback(CAN_HandleTypeDef *hcan)
{ BSP_Can_TxComplete(hcan, CAN_TX_MAILBOX2, BSP_CAN_TX_FAILED, 0U); }

void HAL_CAN_ErrorCallback(CAN_HandleTypeDef *hcan)
{
  if (hcan != &hcan1) return;
  uint32_t error = HAL_CAN_GetError(hcan);
  ++bsp_can_diagnostics.error_count;
  bsp_can_diagnostics.last_error_code = error;
  (void)HAL_CAN_ResetError(hcan);
  if (error & HAL_CAN_ERROR_RX_FOV0) ++bsp_can_diagnostics.rx_drop_count;

  /* 位错、无 ACK 等通知不代表邮箱已经结束：硬件可能还在重传。 */
  if (error & (HAL_CAN_ERROR_TX_ALST0 | HAL_CAN_ERROR_TX_TERR0))
    BSP_Can_TxComplete(hcan, CAN_TX_MAILBOX0, BSP_CAN_TX_FAILED, error);
  if (error & (HAL_CAN_ERROR_TX_ALST1 | HAL_CAN_ERROR_TX_TERR1))
    BSP_Can_TxComplete(hcan, CAN_TX_MAILBOX1, BSP_CAN_TX_FAILED, error);
  if (error & (HAL_CAN_ERROR_TX_ALST2 | HAL_CAN_ERROR_TX_TERR2))
    BSP_Can_TxComplete(hcan, CAN_TX_MAILBOX2, BSP_CAN_TX_FAILED, error);
}
