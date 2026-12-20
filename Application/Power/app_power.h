#ifndef APP_POWER_H
#define APP_POWER_H

#include <stdint.h>

typedef enum
{
  POWER_SWITCH_ON = 0,
  POWER_SWITCH_OFF = 1
} PowerSwitchState_t;

typedef enum
{
  POWER_FAULT_NONE = 0,
  POWER_FAULT_POWER_CUT,
  POWER_FAULT_OVERCURRENT,
  POWER_FAULT_ADC,
  POWER_FAULT_WATCHDOG
} PowerFault_t;

typedef enum
{
  POWER_CHANNEL_CHASSIS = 0U,
  POWER_CHANNEL_OTHER,
  POWER_CHANNEL_GIMBAL = POWER_CHANNEL_OTHER, /* Legacy name, same channel 1. */
  POWER_CHANNEL_COUNT
} PowerChannel_t;

typedef struct
{
  uint16_t adc_raw;
  uint32_t current_ma;
  uint32_t current_avg_ma;
  uint32_t power_w;
  uint32_t power_avg_w;
  uint32_t power_peak_w;
  uint32_t current_limit_ma;
  uint16_t power_limit_w;
  uint16_t buffer_deci_j;
  uint8_t power_limit_exceeded;
  uint8_t saturation_risk;
  uint8_t power_cut_active;
  uint8_t overcurrent_active;
  uint32_t power_cut_count;
  uint32_t overcurrent_count;
  PowerFault_t last_fault;
  PowerSwitchState_t switch_state;
  PowerSwitchState_t requested_state;
  uint8_t power_control_enabled; /* Chassis PDF energy algorithm; other channel stays disabled. */
  uint32_t power_limit_mw;
  uint32_t buffer_mj;
  uint32_t buffer_max_mj;
  uint16_t buffer_max_deci_j;
} PowerChannelState_t;

typedef struct
{
  PowerChannelState_t channel[POWER_CHANNEL_COUNT];
  uint32_t adc_start_count;
  uint32_t adc_success_count; /* Completed two-channel pairs. */
  uint32_t adc_consecutive_failure_count;
  uint8_t adc_fault_active;
  uint8_t sampling_enabled;
} PowerMonitorState_t;

typedef enum
{
  POWER_DEBUG_NONE = 0U,
  POWER_DEBUG_OFF,
  POWER_DEBUG_ON,
  POWER_DEBUG_CLEAR_OVERCURRENT
} PowerDebugCommand_t;

typedef struct
{
  PowerDebugCommand_t command;
  uint8_t accepted;
  uint32_t sequence;
} PowerDebugChannel_t;

/* Write command, then resume. Status/measurement fields are observation only. */
extern volatile PowerDebugChannel_t power_debug[POWER_CHANNEL_COUNT];

typedef struct
{
  uint32_t chassis_power_avg_w;
  uint32_t chassis_power_peak_w;
  uint32_t chassis_current_avg_ma;
  uint32_t gimbal_current_avg_ma;
  uint32_t gimbal_power_avg_w;
  uint32_t gimbal_power_peak_w;
  uint16_t gimbal_power_limit_w;
  uint16_t gimbal_buffer_deci_j;
  uint8_t gimbal_power_cut_active;
  uint8_t gimbal_power_limit_exceeded;
  uint8_t gimbal_adc_fault_active;
  uint8_t gimbal_fire_prohibited;
  uint8_t power_limit_exceeded;
  uint8_t measurement_saturation_risk;
  uint16_t power_buffer_deci_j;
  uint16_t power_limit_w;
  uint32_t current_limit_ma;
  uint32_t gimbal_current_limit_ma;
  uint8_t power_cut_active;
  uint8_t current_overload_active;
  uint8_t gimbal_current_overload_active;
  uint8_t adc_fault_active;
  uint8_t fire_prohibited;
  PowerSwitchState_t switch_chassis;
  PowerSwitchState_t switch_reserved;
} PowerReportSnapshot_t;

typedef struct
{
  uint16_t adc_chassis_raw;
  uint16_t adc_gimbal_raw;
  uint32_t chassis_current_ma;
  uint32_t gimbal_current_ma;
  uint32_t chassis_power_w;
  uint32_t gimbal_power_w;
  uint32_t adc_start_count;
  uint32_t adc_success_count;
  uint32_t adc_consecutive_failure_count;
  uint8_t measurement_saturation_risk;
} PowerRawSnapshot_t;

typedef struct
{
  uint32_t power_cut_count;
  uint32_t current_overload_count;
  uint32_t gimbal_current_overload_count;
  uint8_t power_cut_active;
  uint32_t gimbal_power_cut_count;
  uint8_t gimbal_power_cut_active;
  uint8_t gimbal_current_overload_active;
  uint8_t gimbal_adc_fault_active;
  PowerFault_t gimbal_last_fault;
  uint8_t current_overload_active;
  uint8_t adc_fault_active;
  PowerFault_t last_fault;
} PowerFaultSnapshot_t;

extern volatile PowerMonitorState_t power_monitor;

void APP_Power_SetBusVoltage(uint16_t millivolts);
uint16_t APP_Power_GetBusVoltage(void);
void APP_Power_Init(uint8_t watchdog_reset_detected);
void APP_Power_Process(void);
void APP_Power_GetStateSnapshot(PowerMonitorState_t *snapshot);
/* Channel 0 chassis / 1 other. Uses the existing power-control conditions. */
uint8_t APP_Power_SetOutputState(PowerChannel_t channel, PowerSwitchState_t state);
uint8_t APP_Power_GetLatestReportSnapshot(PowerReportSnapshot_t *snapshot,
                                           uint32_t *sequence);
void APP_Power_GetRawSnapshot(PowerRawSnapshot_t *snapshot);
void APP_Power_GetFaultSnapshot(PowerFaultSnapshot_t *snapshot);
uint8_t APP_Power_SetApplicationPowerLimit(uint16_t power_limit_w);
uint8_t APP_Power_SetChassisPowerLimitMilliwatt(uint32_t power_limit_mw);
uint8_t APP_Power_SetApplicationBufferEnergy(uint16_t buffer_energy_deci_j);
uint8_t APP_Power_SetSafetyCurrentLimit(uint32_t current_limit_ma);
uint8_t APP_Power_SetGimbalCurrentLimit(uint32_t current_limit_ma);
uint8_t APP_Power_SetGimbalPowerLimit(uint16_t power_limit_w);
uint8_t APP_Power_SetGimbalBufferEnergy(uint16_t buffer_deci_j);
uint8_t APP_Power_ForceChassisState(PowerSwitchState_t state);
/* Legacy Force/Reserved names do not bypass power-control conditions. */
uint8_t APP_Power_ForceReservedState(PowerSwitchState_t state);
uint8_t APP_Power_RequestChassisOn(void);
uint8_t APP_Power_RequestReservedOn(void);
uint8_t APP_Power_ClearChannelOvercurrent(PowerChannel_t channel);
uint8_t APP_Power_SetControlEnabled(PowerChannel_t channel, uint8_t enabled);
void APP_Power_OverLimitCallback(void);
uint8_t APP_Power_SetOutputs(uint8_t mask, uint8_t values);
/* 仅旁路测量/功率/过流导致的关断；不代替明确开关命令。 */
uint8_t APP_Power_SetEmergency(uint8_t enabled);
uint8_t APP_Power_GetEmergency(void);

#endif /* APP_POWER_H */
