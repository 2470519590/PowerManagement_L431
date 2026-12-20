/* 用 HAL 回调模拟硬件重发、完成和取消。 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "can.h"
#include "../Bsp/bsp_can.c"

static CAN_TypeDef regs;
CAN_HandleTypeDef hcan1 = {&regs};
static uint32_t tick, calls, chosen, hal_error, enabled_notifications;

uint32_t HAL_GetTick(void) { return tick; }
uint32_t HAL_CAN_AddTxMessage(CAN_HandleTypeDef *h, CAN_TxHeaderTypeDef *hdr,
                             uint8_t *data, uint32_t *mailbox)
{
  assert(h == &hcan1);
  assert((hdr->StdId == 0x333 && hdr->DLC == 8 && data[0] == 0x5a) ||
         (hdr->StdId == 0x30f && hdr->DLC == 0 && data[0] == 0));
  assert(data[7] == 0);
  *mailbox = 1U << chosen;
  ++calls;
  return HAL_OK;
}
uint32_t HAL_CAN_GetError(CAN_HandleTypeDef *h) { (void)h; return hal_error; }
uint32_t HAL_CAN_ResetError(CAN_HandleTypeDef *h) { (void)h; hal_error = 0U; return HAL_OK; }
uint32_t HAL_CAN_Start(CAN_HandleTypeDef *h) { (void)h; return HAL_OK; }
uint32_t HAL_CAN_ActivateNotification(CAN_HandleTypeDef *h, uint32_t n)
{ (void)h; enabled_notifications = n; return HAL_OK; }
uint32_t HAL_CAN_ConfigFilter(CAN_HandleTypeDef *h, CAN_FilterTypeDef *f)
{ (void)h; (void)f; return HAL_OK; }
uint32_t HAL_CAN_GetRxMessage(CAN_HandleTypeDef *h, uint32_t f, CAN_RxHeaderTypeDef *r, uint8_t *d)
{ (void)h; (void)f; (void)r; (void)d; return 1U; }

static void Reset(uint32_t mailbox, uint32_t now)
{
  memset(&regs, 0, sizeof(regs));
  tick = now; calls = hal_error = 0U; chosen = mailbox;
  assert(BSP_Can_Init());
  assert((enabled_notifications & (CAN_IT_TX_MAILBOX_EMPTY | CAN_IT_ERROR)) ==
         (CAN_IT_TX_MAILBOX_EMPTY | CAN_IT_ERROR));
}

int main(void)
{
  void (*const complete[])(CAN_HandleTypeDef *) = {
    HAL_CAN_TxMailbox0CompleteCallback, HAL_CAN_TxMailbox1CompleteCallback,
    HAL_CAN_TxMailbox2CompleteCallback
  };
  void (*const abort[])(CAN_HandleTypeDef *) = {
    HAL_CAN_TxMailbox0AbortCallback, HAL_CAN_TxMailbox1AbortCallback, HAL_CAN_TxMailbox2AbortCallback
  };
  const uint32_t terr[] = {HAL_CAN_ERROR_TX_TERR0, HAL_CAN_ERROR_TX_TERR1, HAL_CAN_ERROR_TX_TERR2};
  uint8_t data[8] = {0x5a};
  for (unsigned mailbox = 0; mailbox < 3; ++mailbox) {
    Reset(mailbox, 0U);
    assert(BSP_Can_SendStart(0x333, data, 8));
    assert(!BSP_Can_SendStart(0x333, data, 8));
    hal_error = HAL_CAN_ERROR_ACK;
    HAL_CAN_ErrorCallback(&hcan1);
    assert(bsp_can_diagnostics.error_count == 1U && bsp_can_diagnostics.tx_error_count == 0U);
    assert(hal_error == 0U && BSP_Can_SendPoll() == BSP_CAN_TX_PENDING && calls == 1U);
    complete[mailbox](&hcan1);
    assert(BSP_Can_SendPoll() == BSP_CAN_TX_OK && BSP_Can_SendPoll() == BSP_CAN_TX_IDLE);
    assert(bsp_can_diagnostics.tx_count == 1U && calls == 1U);

    Reset(mailbox, 0U);
    assert(BSP_Can_SendStart(0x333, data, 8));
    hal_error = terr[mailbox];
    HAL_CAN_ErrorCallback(&hcan1);
    assert(BSP_Can_SendPoll() == BSP_CAN_TX_FAILED);
    assert(bsp_can_diagnostics.tx_error_count == 1U && calls == 1U);

    Reset(mailbox, UINT32_MAX - 2U);
    assert(BSP_Can_SendStart(0x30f, NULL, 0));
    tick += 4U;
    assert(BSP_Can_SendPoll() == BSP_CAN_TX_PENDING && regs.TSR == 0U);
    ++tick;
    assert(BSP_Can_SendPoll() == BSP_CAN_TX_PENDING && regs.TSR == (0x80U << (8U * mailbox)));
    assert(!BSP_Can_SendStart(0x333, data, 8));
    regs.TSR = 0U;
    assert(BSP_Can_SendPoll() == BSP_CAN_TX_PENDING && regs.TSR == 0U);
    abort[mailbox](&hcan1);
    assert(BSP_Can_SendPoll() == BSP_CAN_TX_FAILED);
    assert(bsp_can_diagnostics.tx_timeout_count == 1U && bsp_can_diagnostics.tx_error_count == 1U);
  }
  Reset(0U, 0U);
  regs.ESR = CAN_ESR_BOFF;
  BSP_Can_Task(); BSP_Can_Task();
  assert(bsp_can_diagnostics.bus_off_count == 1U && !BSP_Can_SendStart(0x333, data, 8));
  regs.ESR = 0U;
  BSP_Can_Task();
  assert(bsp_can_diagnostics.recovery_count == 1U && BSP_Can_SendStart(0x333, data, 8));
  puts("CAN TX: HAL callbacks, transient errors, timeout/abort and bus-off state PASS");
}
