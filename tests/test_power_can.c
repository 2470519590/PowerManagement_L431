#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "power_can.h"
#include "app_power.h"

volatile PowerMonitorState_t power_monitor;
BSP_CanDiagnostics_t bsp_can_diagnostics;
static uint32_t now = 1234U;
static unsigned sent, reads;
static uint16_t last_tx_id;
static uint8_t last_tx_dlc;
static BSP_CanFrame_t queued;
static uint8_t queued_valid, allow_on = 1U, tx_ok = 1U;
uint32_t HAL_GetTick(void) { return now; }
uint32_t BSP_Critical_Enter(void) { return 0U; }
void BSP_Critical_Exit(uint32_t mask) { (void)mask; }
uint8_t BSP_Watchdog_WasReset(void) { return 1U; }
uint8_t BSP_Can_GetHealth(void) { return 3U; }
uint8_t BSP_Can_Init(void) { bsp_can_diagnostics.ready = 1U; return 1U; }
void BSP_Can_Task(void) {}
uint8_t BSP_Can_Read(BSP_CanFrame_t *r) {
  ++reads;
  if (!queued_valid) return 0U;
  *r = queued; queued_valid = 0U; return 1U;
}
uint8_t BSP_Can_SendStart(uint16_t id, const uint8_t *p, uint8_t n) {
  (void)p; last_tx_id = id; last_tx_dlc = n; ++sent; return tx_ok;
}
uint8_t BSP_Can_SendPoll(void){return tx_ok ? BSP_CAN_TX_OK : BSP_CAN_TX_FAILED;}
static uint8_t emergency;
static uint16_t bus_mv = 11980U;
uint16_t APP_Power_GetBusVoltage(void) { return bus_mv; }
void APP_Power_SetBusVoltage(uint16_t mv) { bus_mv = mv ? mv : 11980U; }
uint8_t APP_Power_GetEmergency(void) {return emergency;}
uint8_t APP_Power_SetEmergency(uint8_t v) {emergency=v;return 1;}
uint8_t APP_Power_SetApplicationPowerLimit(uint16_t v) {power_monitor.channel[0].power_limit_w=v;return 1U;}
uint8_t APP_Power_SetChassisPowerLimitMilliwatt(uint32_t v) {power_monitor.channel[0].power_limit_mw=v;return 1U;}
uint8_t APP_Power_SetGimbalPowerLimit(uint16_t v) {power_monitor.channel[1].power_limit_w=v;return 1U;}
uint8_t APP_Power_SetSafetyCurrentLimit(uint32_t v) {power_monitor.channel[0].current_limit_ma=v;return 1U;}
uint8_t APP_Power_SetGimbalCurrentLimit(uint32_t v) {power_monitor.channel[1].current_limit_ma=v;return 1U;}
uint8_t APP_Power_SetApplicationBufferEnergy(uint16_t v) {power_monitor.channel[0].buffer_deci_j=v;return 1U;}
uint8_t APP_Power_SetGimbalBufferEnergy(uint16_t v) {power_monitor.channel[1].buffer_deci_j=v;return 1U;}
static uint8_t Switch(unsigned ch, PowerSwitchState_t v) {
  if (v == POWER_SWITCH_ON && !allow_on) return 0U;
  power_monitor.channel[ch].switch_state=v;return 1U;
}
uint8_t APP_Power_SetOutputState(PowerChannel_t ch, PowerSwitchState_t v) { return Switch(ch,v); }
uint8_t APP_Power_SetOutputs(uint8_t mask, uint8_t values) {
  uint8_t ok=1; for(unsigned i=0;i<2;i++) if(mask & (1U<<i))
    if(!Switch((PowerChannel_t)i,(values & (1U<<i)) ? POWER_SWITCH_ON : POWER_SWITCH_OFF)) ok=0;
  return ok;
}
void APP_Power_GetStateSnapshot(PowerMonitorState_t *snapshot) { *snapshot = power_monitor; }
uint8_t APP_Power_ClearChannelOvercurrent(PowerChannel_t ch) {
  if (!allow_on) return 0U;
  power_monitor.channel[ch].overcurrent_active=0;return 1U;
}
uint8_t APP_Power_SetControlEnabled(PowerChannel_t ch, uint8_t enabled) {
  if (ch == POWER_CHANNEL_OTHER && enabled) return 0U;
  power_monitor.channel[ch].power_control_enabled=enabled; return 1U;
}
static uint32_t Read32(const uint8_t *p) {
  return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static BSP_CanFrame_t Request(uint16_t id, uint8_t n, const uint8_t *p) {
  BSP_CanFrame_t r={.standard_id=id,.dlc=n},reply;
  if(p) memcpy(r.data,p,n);
  assert(APP_PowerCan_Handle(&r,&reply)); assert(reply.standard_id==id+1 && reply.dlc==8);
  return reply;
}
static BSP_CanFrame_t Param(uint16_t cmd, uint8_t id, uint8_t ch, uint32_t v) {
  static uint8_t sequence;
  uint8_t p[8]={id,ch,(uint8_t)v,(uint8_t)(v>>8),(uint8_t)(v>>16),(uint8_t)(v>>24),sequence++,0U};
  BSP_CanFrame_t a=Request(cmd,8,p);assert(a.data[0]==id && a.data[1]==ch && a.data[6]==p[6]);return a;
}
int main(void) {
  APP_PowerCan_Init();
  assert(sent == 1 && last_tx_id == 0x30FU && last_tx_dlc == 0U);
  for(unsigned i=0;i<100;i++) APP_PowerCan_Task();
  assert(sent == 1 && reads == 100 && power_can_diagnostics.can_ready);
  assert(!power_can_diagnostics.replies && !power_can_diagnostics.tx_failed);
  sent = 0;
  BSP_CanFrame_t a=Request(POWER_CAN_PING,0,NULL);
  assert(a.data[0]==1 && a.data[1]==6 && a.data[2]==3 && a.data[3]==2 && Read32(a.data+4)==now);
  power_monitor.channel[0].current_avg_ma=1234;
  power_monitor.channel[1].current_avg_ma=2345;
  a=Request(POWER_CAN_CHASSIS_QUERY,0,NULL);
  assert(a.data[0]==0xcc && a.data[1]==0x2e && a.data[2]==0xd2 && a.data[3]==4);
  assert(Read32(a.data+4)==14783);
  a=Request(POWER_CAN_OTHER_QUERY,0,NULL); assert(Read32(a.data+4)==28093);
  power_monitor.channel[0].overcurrent_active=1;
  power_monitor.channel[1].switch_state=POWER_SWITCH_OFF;
  power_monitor.channel[0].power_cut_active=1;
  power_monitor.adc_fault_active=1; power_monitor.sampling_enabled=1;
  uint8_t robot[8]={2,9};a=Request(POWER_CAN_ROBOT_SET,8,robot);assert(!a.data[2] && a.data[3]==2);
  a=Request(POWER_CAN_STATUS_QUERY,0,NULL);
  assert(a.data[0]==(2|4|32|128) && a.data[1]==1 && a.data[2]==3 && a.data[4]==0);
  uint8_t shared[2];APP_PowerCan_GetStatus(shared);assert(!memcmp(shared,a.data,2));
  robot[0]=3;a=Request(POWER_CAN_ROBOT_SET,8,robot);assert(a.data[2]==1 && a.data[3]==2);
  a=Param(POWER_CAN_PARAM_WRITE,1,0,40);assert(!a.data[7] && Read32(a.data+2)==40);
  a=Param(POWER_CAN_PARAM_WRITE,1,1,75);assert(!a.data[7] && Read32(a.data+2)==75);
  a=Param(POWER_CAN_PARAM_WRITE,1,0,0);assert(a.data[7]==1 && Read32(a.data+2)==40);
  a=Param(POWER_CAN_PARAM_WRITE,1,0,1001);assert(a.data[7]==1 && Read32(a.data+2)==40);
  a=Param(POWER_CAN_PARAM_WRITE,1,0,128);assert(a.data[7]==1 && Read32(a.data+2)==40);
  a=Param(POWER_CAN_PARAM_WRITE,1,1,1000);assert(!a.data[7] && Read32(a.data+2)==1000);
  a=Param(POWER_CAN_PARAM_READ,1,0,0);assert(!a.data[7] && Read32(a.data+2)==40);
  a=Param(POWER_CAN_PARAM_READ,1,0,1);assert(a.data[7]==1);
  a=Param(POWER_CAN_PARAM_WRITE,2,0,5000);assert(!a.data[7]);
  a=Param(POWER_CAN_PARAM_WRITE,2,1,16501);assert(a.data[7]==1);
  a=Param(POWER_CAN_PARAM_WRITE,3,0,151);assert(!a.data[7]);
  a=Param(POWER_CAN_PARAM_WRITE,3,1,65536);assert(a.data[7]==1);
  a=Param(POWER_CAN_PARAM_WRITE,4,0,0);assert(!a.data[7] && Read32(a.data+2)==0);
  allow_on=0;a=Param(POWER_CAN_PARAM_WRITE,4,0,1);assert(a.data[7]==2 && Read32(a.data+2)==0);
  a=Param(POWER_CAN_PARAM_WRITE,5,0,0);assert(a.data[7]==2);
  allow_on=1;a=Param(POWER_CAN_PARAM_WRITE,5,0,0);assert(!a.data[7] && !Read32(a.data+2));
  a=Param(POWER_CAN_PARAM_WRITE,1,2,1);assert(a.data[7]==1);
  a=Param(POWER_CAN_PARAM_WRITE,6,0,1);assert(!a.data[7] && Read32(a.data+2)==1);
  a=Request(POWER_CAN_STATUS_QUERY,0,NULL);assert(a.data[4]==3);
  a=Param(POWER_CAN_PARAM_WRITE,6,1,1);assert(a.data[7]==2);
  a=Request(POWER_CAN_STATUS_QUERY,0,NULL);assert(a.data[4]==3);
  a=Param(POWER_CAN_PARAM_WRITE,6,0,0);assert(!a.data[7]);
  a=Request(POWER_CAN_STATUS_QUERY,0,NULL);assert(a.data[4]==0);
  power_monitor.channel[0].buffer_max_deci_j=750;
  uint8_t ch=0;a=Request(POWER_CAN_ENERGY_QUERY,1,&ch);
  assert(a.data[0]==0 && a.data[2]==40 && (a.data[4]|(a.data[5]<<8))==750 && a.data[6]==151);
  a=Request(POWER_CAN_FAULT_QUERY,0,NULL);assert(a.data[1]==1 && a.data[4]==2);
  BSP_CanFrame_t r={.standard_id=0x120,.dlc=1},out;
  assert(!APP_PowerCan_Handle(&r,&out));
  r.standard_id=POWER_CAN_STATUS_QUERY;assert(!APP_PowerCan_Handle(&r,&out));
  r.dlc=8;memset(r.data,0,8);assert(APP_PowerCan_Handle(&r,&out));
  r.data[7]=1;assert(!APP_PowerCan_Handle(&r,&out));
  queued=(BSP_CanFrame_t){.standard_id=POWER_CAN_STATUS_QUERY};queued_valid=1;
  APP_PowerCan_Task();assert(sent==1 && last_tx_id==POWER_CAN_STATUS_REPLY && last_tx_dlc==8 && power_can_diagnostics.replies==0);
  APP_PowerCan_Task();assert(power_can_diagnostics.replies==1);
  tx_ok=0;queued_valid=1;APP_PowerCan_Task();
  assert(power_can_diagnostics.tx_failed==1 && power_can_diagnostics.replies==1);
  APP_PowerCan_Task();assert(sent==2); /* failed response never becomes an unsolicited resend */
  BSP_CanFrame_t voltage = {.standard_id=0x322,.dlc=8,.data={9,0,0x0c,0x30}};
  assert(APP_PowerCan_Handle(&voltage,&a) && a.standard_id==0x323 && !a.data[7]);
  assert(Read32(a.data+2)==12300U);
  BSP_CanFrame_t sample = {.standard_id=0x332};
  assert(APP_PowerCan_Handle(&sample,&a) && a.data[0]==0x0c && a.data[1]==0x30);
  voltage.data[2]=voltage.data[3]=0;
  assert(APP_PowerCan_Handle(&voltage,&a) && !a.data[7] && Read32(a.data+2)==11980U);
  puts("power CAN: startup announcement, query/reply, dual-channel telemetry, shared PDF state, setters/readback/errors: PASS");
}
