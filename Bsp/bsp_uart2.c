#include "bsp_uart2.h"
#include "usart.h"
#include <string.h>

#define TX_DEPTH 8U
#define RX_SIZE 256U
#define IRQ_PRIORITY 13U

static DMA_HandleTypeDef rx_dma, tx_dma;
static uint8_t rx_buffer[RX_SIZE];
static volatile uint32_t rx_laps;
static uint32_t rx_read;
static uint8_t tx_queue[TX_DEPTH][BSP_UART2_TX_MAX_LENGTH];
static uint16_t tx_length[TX_DEPTH];
static uint8_t tx_head;
static volatile uint8_t tx_tail, tx_busy;
static volatile uint8_t rx_restart, dma_restart;

BSP_Uart2Diagnostics_t bsp_uart2_diagnostics;

static void InitDma(DMA_HandleTypeDef *dma, DMA_Channel_TypeDef *channel,
                    uint32_t direction, uint32_t mode)
{
  dma->Instance = channel;
  dma->Init.Request = DMA_REQUEST_2;
  dma->Init.Direction = direction;
  dma->Init.PeriphInc = DMA_PINC_DISABLE;
  dma->Init.MemInc = DMA_MINC_ENABLE;
  dma->Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
  dma->Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
  dma->Init.Mode = mode;
  dma->Init.Priority = DMA_PRIORITY_LOW;
  if (HAL_DMA_Init(dma) != HAL_OK) Error_Handler();
}

static void StartRx(void)
{
  rx_laps = 0U;
  rx_read = 0U;
  if (HAL_UART_Receive_DMA(&huart2, rx_buffer, RX_SIZE) != HAL_OK)
    rx_restart = 1U;
  else
    __HAL_DMA_DISABLE_IT(&rx_dma, DMA_IT_HT);
}

void BSP_Uart2_Init(void)
{
  __HAL_RCC_DMA1_CLK_ENABLE();
  InitDma(&rx_dma, DMA1_Channel6, DMA_PERIPH_TO_MEMORY, DMA_CIRCULAR);
  InitDma(&tx_dma, DMA1_Channel7, DMA_MEMORY_TO_PERIPH, DMA_NORMAL);
  __HAL_LINKDMA(&huart2, hdmarx, rx_dma);
  __HAL_LINKDMA(&huart2, hdmatx, tx_dma);
  HAL_NVIC_SetPriority(DMA1_Channel6_IRQn, IRQ_PRIORITY, 0U);
  HAL_NVIC_SetPriority(DMA1_Channel7_IRQn, IRQ_PRIORITY, 0U);
  HAL_NVIC_SetPriority(USART2_IRQn, IRQ_PRIORITY, 0U);
  HAL_NVIC_EnableIRQ(DMA1_Channel6_IRQn);
  HAL_NVIC_EnableIRQ(DMA1_Channel7_IRQn);
  HAL_NVIC_EnableIRQ(USART2_IRQn);
  StartRx();
}

void BSP_Uart2_Task(void)
{
  if (dma_restart != 0U) {
    dma_restart = 0U;
    (void)HAL_UART_AbortTransmit(&huart2);
    if (tx_busy != 0U) {
      tx_tail = (uint8_t)((tx_tail + 1U) % TX_DEPTH);
      tx_busy = 0U;
      ++bsp_uart2_diagnostics.tx_drop_count;
    }
  }
  if (rx_restart != 0U) {
    rx_restart = 0U;
    (void)HAL_UART_AbortReceive(&huart2);
    StartRx();
    if (rx_restart == 0U) ++bsp_uart2_diagnostics.recover_count;
  }
  /* 只在主循环提交 TX，完成中断只归还缓冲区。 */
  if (tx_busy == 0U && tx_tail != tx_head) {
    tx_busy = 1U;
    if (HAL_UART_Transmit_DMA(&huart2, tx_queue[tx_tail], tx_length[tx_tail]) != HAL_OK)
      tx_busy = 0U;
  }
}

uint8_t BSP_Uart2_Send(const uint8_t *data, uint16_t length)
{
  uint8_t next = (uint8_t)((tx_head + 1U) % TX_DEPTH);
  if (length == 0U || length > BSP_UART2_TX_MAX_LENGTH || next == tx_tail) {
    ++bsp_uart2_diagnostics.tx_drop_count;
    return 0U;
  }
  memcpy(tx_queue[tx_head], data, length);
  tx_length[tx_head] = length;
  tx_head = next;
  return 1U;
}

uint8_t BSP_Uart2_ReadByte(uint8_t *data)
{
  uint32_t laps, pending, left;
  if (rx_restart != 0U) return 0U;
  /* NDTR 和回卷计数跨中断读取；TC 未处理时也计入该次回卷。 */
  do {
    laps = rx_laps;
    pending = DMA1->ISR & DMA_ISR_TCIF6;
    left = __HAL_DMA_GET_COUNTER(&rx_dma);
  } while (laps != rx_laps || pending != (DMA1->ISR & DMA_ISR_TCIF6));
  if (left == 0U || rx_restart != 0U) return 0U;
  uint32_t write = (laps + (pending != 0U)) * RX_SIZE + RX_SIZE - left;
  /* CNDTR can reload before TCIF is visible. Re-sample on the next poll. */
  uint32_t available = write - rx_read;
  if (available > INT32_MAX) return 0U;
  if (available > RX_SIZE) {
    bsp_uart2_diagnostics.rx_drop_count += available - RX_SIZE;
    rx_read = write - RX_SIZE;
  }
  if (write == rx_read) return 0U;
  __DMB();
  *data = rx_buffer[rx_read++ % RX_SIZE];
  return 1U;
}

void DMA1_Channel6_IRQHandler(void) { HAL_DMA_IRQHandler(&rx_dma); }
void DMA1_Channel7_IRQHandler(void) { HAL_DMA_IRQHandler(&tx_dma); }

void BSP_Uart2_OnTxCplt(UART_HandleTypeDef *huart)
{
  (void)huart;
  tx_tail = (uint8_t)((tx_tail + 1U) % TX_DEPTH);
  tx_busy = 0U;
}

void BSP_Uart2_OnRxCplt(UART_HandleTypeDef *huart)
{
  (void)huart;
  ++rx_laps;
}

void BSP_Uart2_OnError(UART_HandleTypeDef *huart)
{
  uint32_t error = HAL_UART_GetError(huart);
  ++bsp_uart2_diagnostics.error_count;
  bsp_uart2_diagnostics.last_error_code = error;
  if ((error & HAL_UART_ERROR_DMA) != 0U) dma_restart = 1U;
  rx_restart = 1U;
}
