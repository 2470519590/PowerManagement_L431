/* 运行真实BSP发送函数：仲裁失败不丢帧，位错不盲重试，预算不因重试刷新。 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "can.h"
#include "../Bsp/bsp_can.c"
static CAN_TypeDef regs;
CAN_HandleTypeDef hcan1={&regs};
static uint32_t tick, calls, scenario, chosen, aborts;
uint32_t HAL_GetTick(void){return scenario==4 ? tick++ : tick;}
uint32_t HAL_CAN_AddTxMessage(CAN_HandleTypeDef*h,CAN_TxHeaderTypeDef*hdr,uint8_t*d,uint32_t*m){
 (void)h;assert(hdr->StdId==0x333 && hdr->DLC==8 && d[0]==0x5a);
 *m=1U<<chosen;calls++;tick++;
 uint32_t flags=3U; /* RQCP+TXOK */
 if(scenario==1 && calls<3)flags=5U; /* RQCP+ALST */
 if(scenario==2)flags=9U; /* RQCP+TERR */
 if(scenario==3)flags=5U; /* 仲裁一直输 */
 if(scenario==4)flags=0U; /* 一直等不到完成 */
 regs.TSR=flags<<(8*chosen);return HAL_OK;
}
uint32_t HAL_CAN_AbortTxRequest(CAN_HandleTypeDef*h,uint32_t m){(void)h;(void)m;aborts++;return HAL_OK;}
uint32_t HAL_CAN_GetError(CAN_HandleTypeDef*h){(void)h;return 0;}
uint32_t HAL_CAN_GetState(CAN_HandleTypeDef*h){(void)h;return HAL_CAN_STATE_LISTENING;}
uint32_t HAL_CAN_Start(CAN_HandleTypeDef*h){(void)h;return HAL_OK;}
uint32_t HAL_CAN_Stop(CAN_HandleTypeDef*h){(void)h;return HAL_OK;}
uint32_t HAL_CAN_ActivateNotification(CAN_HandleTypeDef*h,uint32_t n){(void)h;(void)n;return HAL_OK;}
uint32_t HAL_CAN_ConfigFilter(CAN_HandleTypeDef*h,CAN_FilterTypeDef*f){(void)h;(void)f;return HAL_OK;}
uint32_t HAL_CAN_GetRxMessage(CAN_HandleTypeDef*h,uint32_t f,CAN_RxHeaderTypeDef*r,uint8_t*d){(void)h;(void)f;(void)r;(void)d;return 1;}
static void reset(uint32_t s,uint32_t mailbox,uint32_t now){
 memset(&regs,0,sizeof(regs));memset(&bsp_can_diagnostics,0,sizeof(bsp_can_diagnostics));
 memset((void*)&bsp_can_trace,0,sizeof(bsp_can_trace));
 bsp_can_diagnostics.ready=1;tick=now;calls=aborts=0;scenario=s;chosen=mailbox;
 BSP_Can_ResetTx();
}
int main(void){
 uint8_t data[8]={0x5a};
 for(uint32_t mailbox=0;mailbox<3;mailbox++){
  reset(1,mailbox,0);assert(BSP_Can_Send(0x333,data,8));
  assert(calls==3 && bsp_can_diagnostics.tx_count==1 && bsp_can_diagnostics.tx_error_count==0);
  assert(bsp_can_diagnostics.tx_arbitration_retry_count==2 && bsp_can_diagnostics.tx_arbitration_lost_count==2);
  assert(bsp_can_trace.first_fault_tsr==(5U<<(8*mailbox)));
  assert(bsp_can_trace.tx_log[0].tsr==(5U<<(8*mailbox)));
  reset(2,mailbox,0);assert(!BSP_Can_Send(0x333,data,8));
  assert(calls==1 && bsp_can_diagnostics.tx_bus_error_count==1 && !bsp_can_diagnostics.tx_arbitration_retry_count);
  assert(bsp_can_trace.tx_log[0].tsr==(9U<<(8*mailbox)));
  reset(3,mailbox,UINT32_MAX-2U);assert(!BSP_Can_Send(0x333,data,8));
  assert(calls>=2 && calls<=5 && bsp_can_diagnostics.tx_arbitration_retry_count==calls-1 && bsp_can_diagnostics.tx_error_count==1);
  assert((uint32_t)(tick-(UINT32_MAX-2U))==5U);
  reset(4,mailbox,0);assert(!BSP_Can_Send(0x333,data,8));
  assert(calls==1 && aborts==1 && bsp_can_trace.tx_timeout==1);
 }
 reset(4,0,0);assert(BSP_Can_SendStart(0x333,data,8));
 unsigned saved_calls=calls;uint32_t saved_tick=tick;
 assert(BSP_Can_SendPoll()==BSP_CAN_TX_PENDING);
 assert(calls==saved_calls && tick-saved_tick<=1); /* 返回，不原地等5ms */
 assert(!BSP_Can_SendStart(0x333,data,8));
 regs.TSR=CAN_TSR_RQCP0|CAN_TSR_TXOK0;
 assert(BSP_Can_SendPoll()==BSP_CAN_TX_OK && BSP_Can_SendPoll()==BSP_CAN_TX_IDLE);
 puts("CAN TX: arbitration retry, error separation, 3 mailboxes, timeout and tick wrap PASS");
}
