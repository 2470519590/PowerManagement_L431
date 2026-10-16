#ifndef BSP_ADC_H
#define BSP_ADC_H

#include <stdint.h>

typedef enum
{
  BSP_ADC_CHANNEL_CHASSIS = 0U,
  BSP_ADC_CHANNEL_GIMBAL = 1U
} BSP_AdcChannel_t;

typedef void (*BSP_AdcSampleCallback_t)(BSP_AdcChannel_t channel, uint16_t adc_raw);

typedef enum
{
  BSP_ADC_STATUS_OK = 0U,
  BSP_ADC_STATUS_BUSY,
  BSP_ADC_STATUS_ERROR
} BSP_AdcStatus_t;

uint8_t BSP_Adc_Calibrate(void);
BSP_AdcStatus_t BSP_Adc_StartPair(void);
void BSP_Adc_RegisterSampleCallback(BSP_AdcSampleCallback_t callback);
void BSP_Adc_IrqHandler(void);

#endif /* BSP_ADC_H */
