#include "bsp_adc.h"
#include "adc.h"

static BSP_AdcSampleCallback_t sample_callback;
static BSP_AdcChannel_t active_channel;
static volatile uint8_t sample_pair_in_progress;
static uint8_t secondary_start_pending;

static HAL_StatusTypeDef StartChannel(BSP_AdcChannel_t channel)
{
  ADC_ChannelConfTypeDef config = {0};
  config.Channel = channel == BSP_ADC_CHANNEL_CHASSIS ? ADC_CHANNEL_10 : ADC_CHANNEL_11;
  config.Rank = ADC_REGULAR_RANK_1;
  config.SamplingTime = ADC_SAMPLETIME_47CYCLES_5;
  config.SingleDiff = ADC_SINGLE_ENDED;
  config.OffsetNumber = ADC_OFFSET_NONE;
  if (HAL_ADC_ConfigChannel(&hadc1, &config) != HAL_OK) return HAL_ERROR;
  active_channel = channel;
  return HAL_ADC_Start_IT(&hadc1);
}

uint8_t BSP_Adc_Calibrate(void)
{
  sample_pair_in_progress = 0U;
  secondary_start_pending = 0U;
  return (HAL_ADCEx_Calibration_Start(&hadc1, ADC_SINGLE_ENDED) == HAL_OK)
             ? 1U
             : 0U;
}

BSP_AdcStatus_t BSP_Adc_StartPair(void)
{
  if (sample_pair_in_progress) return BSP_ADC_STATUS_BUSY;
  sample_pair_in_progress = 1U;
  HAL_StatusTypeDef status = StartChannel(BSP_ADC_CHANNEL_CHASSIS);

  if (status == HAL_OK)
  {
    return BSP_ADC_STATUS_OK;
  }
  if (status == HAL_BUSY)
  {
    sample_pair_in_progress = 0U;
    return BSP_ADC_STATUS_BUSY;
  }
  sample_pair_in_progress = 0U;
  return BSP_ADC_STATUS_ERROR;
}

void BSP_Adc_RegisterSampleCallback(BSP_AdcSampleCallback_t callback)
{
  sample_callback = callback;
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  if ((hadc == NULL) || (hadc->Instance != ADC1) || (sample_callback == NULL))
  {
    return;
  }

  uint16_t raw = (uint16_t)HAL_ADC_GetValue(hadc);
  BSP_AdcChannel_t channel = active_channel;
  if (HAL_ADC_Stop_IT(hadc) != HAL_OK) { sample_pair_in_progress = 0U; return; }
  sample_callback(channel, raw);
  if (channel == BSP_ADC_CHANNEL_CHASSIS) secondary_start_pending = 1U;
  else sample_pair_in_progress = 0U;
}

void BSP_Adc_IrqHandler(void)
{
  HAL_ADC_IRQHandler(&hadc1);
  /* HAL clears EOC/EOS after its callback. Start only after that cleanup. */
  if (secondary_start_pending)
  {
    secondary_start_pending = 0U;
    if (StartChannel(BSP_ADC_CHANNEL_GIMBAL) != HAL_OK) sample_pair_in_progress = 0U;
  }
}
