#ifndef POWER_LINK_HW_TEST_HAL_H
#define POWER_LINK_HW_TEST_HAL_H
#include <stdint.h>
typedef struct { uint32_t CR1, PSC, ARR, CCR1, CCMR1, CCER, EGR, SR, DIER; } Timer;
typedef struct { uint32_t CCR, CPAR, CMAR, CNDTR; } Channel;
typedef struct { uint32_t ISR, IFCR; } Dma;
typedef struct { uint32_t CSELR; } Selector;
typedef struct { uint32_t CFGR; } Rcc;
typedef struct { uint32_t BSRR; } Gpio;
typedef struct { uint32_t Pin, Mode, Pull, Speed; } GPIO_InitTypeDef;
extern Timer timer;
extern Channel ch2, ch5;
extern Dma dma;
extern Selector selector;
extern Rcc rcc;
extern Gpio test_gpio;
#define TIM2 (&timer)
#define DMA1_Channel2 (&ch2)
#define DMA1_Channel5 (&ch5)
#define DMA1 (&dma)
#define DMA1_CSELR (&selector)
#define RCC (&rcc)
#define GPIOC (&test_gpio)
#define GPIO_PIN_0 1U
#define GPIO_PIN_RESET 0U
#define GPIO_MODE_OUTPUT_PP 1U
#define GPIO_NOPULL 0U
#define GPIO_SPEED_FREQ_VERY_HIGH 3U
#define RCC_CFGR_PPRE1 0x700U
#define TIM_CCER_CC1E 1U
#define TIM_EGR_UG 1U
#define DMA_CSELR_C2S 0xF0U
#define DMA_CSELR_C5S 0xF0000U
#define DMA_CSELR_C2S_Pos 4U
#define DMA_CSELR_C5S_Pos 16U
#define DMA_ISR_TEIF2 0x80U
#define DMA_ISR_HTIF2 0x40U
#define DMA_ISR_TCIF2 0x20U
#define DMA_ISR_TEIF5 0x80000U
#define DMA_IFCR_CTEIF2 DMA_ISR_TEIF2
#define DMA_IFCR_CTEIF5 DMA_ISR_TEIF5
#define DMA_IFCR_CGIF2 0x10U
#define DMA_IFCR_CGIF5 0x10000U
#define DMA_CCR_DIR 0x10U
#define DMA_CCR_CIRC 0x20U
#define DMA_CCR_MINC 0x80U
#define DMA_CCR_PSIZE_1 0x200U
#define DMA_CCR_MSIZE_1 0x800U
#define DMA_CCR_PL_1 0x2000U
#define DMA_CCR_HTIE 4U
#define DMA_CCR_TCIE 2U
#define DMA_CCR_TEIE 8U
#define DMA_CCR_EN 1U
#define DMA1_Channel2_IRQn 12U
#define DMA1_Channel5_IRQn 15U
#define TIM_DIER_UDE 0x100U
#define TIM_DIER_CC1DE 0x200U
#define TIM_CR1_CEN 1U
#define MODIFY_REG(reg, clear, set) ((reg) = ((reg) & ~(clear)) | (set))
#define __HAL_RCC_GPIOC_CLK_ENABLE() ((void)0)
#define __HAL_RCC_DMA1_CLK_ENABLE() ((void)0)
#define __HAL_RCC_TIM2_CLK_ENABLE() ((void)0)
extern uint32_t primask;
static inline uint32_t __get_PRIMASK(void) { return primask; }
static inline void __disable_irq(void) { primask = 1; }
static inline void __set_PRIMASK(uint32_t value) { primask = value; }
#define __DMB() __asm__ volatile ("" ::: "memory")
uint32_t HAL_RCC_GetPCLK1Freq(void);
void HAL_GPIO_WritePin(Gpio *, uint32_t, uint32_t);
void HAL_GPIO_Init(Gpio *, GPIO_InitTypeDef *);
void HAL_NVIC_SetPriority(uint32_t, uint32_t, uint32_t);
void HAL_NVIC_EnableIRQ(uint32_t);
#endif
