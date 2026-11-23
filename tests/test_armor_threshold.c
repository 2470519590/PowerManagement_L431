#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../Application/Referee/app_armor_threshold.c"

APP_ArmorEnumDiag_t armor_enum_diag;
static BSP_CanFrame_t sent;
static unsigned writes, saves;
static uint8_t save_ok = 1, have_saved;
static uint32_t saved[4][2];
uint8_t APP_ArmorThresholdStore_Load(uint32_t values[4][2])
{
  if (have_saved) memcpy(values, saved, sizeof(saved));
  return have_saved;
}
uint8_t APP_ArmorThresholdStore_Save(const uint32_t values[4][2])
{
  saves++;
  if (!save_ok) return 0;
  memcpy(saved, values, sizeof(saved)); have_saved = 1; return 1;
}
uint8_t APP_ArmorEnum_IsNodeAssigned(uint8_t node) { return armor_enum_diag.nodes[node - 1].acked; }
uint16_t APP_ArmorEnum_BusinessId(uint8_t node, uint8_t offset) { return 0x130 + (node - 1) * 16 + offset; }
uint8_t BSP_Can_Send(uint16_t id, const uint8_t *data, uint8_t dlc)
{
  sent = (BSP_CanFrame_t){.standard_id = id, .dlc = dlc};
  memcpy(sent.data, data, dlc); writes++; return 1;
}
static void ack(uint8_t result)
{
  uint8_t data[8] = {4, result};
  memcpy(data + 2, sent.data + 1, 4); data[6] = sent.data[6];
  APP_ArmorThreshold_OnAck((sent.standard_id - 0x13B) / 16 + 1, data);
}
static void settle(uint32_t now)
{
  for (unsigned i = 0; i < 12; i++) {
    unsigned before = writes; APP_ArmorThreshold_Task(now);
    if (writes != before) ack(0);
  }
}
int main(void)
{
  APP_ArmorThreshold_Init();
  assert(!APP_ArmorThreshold_Configure(1, 0, 650000));
  assert(saves == 1);
  assert(!APP_ArmorThreshold_Configure(1, 0, 650000) && saves == 1);
  assert(APP_ArmorThreshold_Configure(0, 0, 650000) == 1);
  assert(APP_ArmorThreshold_Configure(1, 0, 1000001) == 1);
  assert(APP_ArmorThreshold_Configure(1, 1, 649999) == 1);
  assert(APP_ArmorThreshold_Configure(1, 2, 650000) == 1);
  assert(APP_ArmorThreshold_Configure(1, 0, 999) == 1);
  assert(APP_ArmorThreshold_Configure(1, 1, 67108865) == 1);
  save_ok = 0;
  assert(APP_ArmorThreshold_Configure(1, 0, 600000) == 2);
  assert(armor_threshold_monitor.values[0][0] == 650000);
  save_ok = 1; APP_ArmorThreshold_Init();
  assert(armor_threshold_monitor.values[0][0] == 650000);
  for (unsigned i = 0; i < 4; i++) {
    armor_enum_diag.nodes[i].acked = 1; armor_enum_diag.nodes[i].uid[0] = i + 1;
  }
  APP_ArmorThreshold_SetMotion(APP_MOTION_STILL, 10); settle(10);
  assert(armor_threshold_monitor.applied_mask == 15);
  assert(armor_threshold_monitor.applied[0] == 650000);
  assert(sent.data[0] == 4 && sent.data[5] == 0 && sent.data[7] == 0 && sent.dlc == 8);
  unsigned before = writes, before_saves = saves;
  settle(500); assert(writes == before && saves == before_saves);
  /* Lost ACK for a high write followed by immediate still must restore low. */
  APP_ArmorThreshold_SetMotion(APP_MOTION_MOVING, 501); APP_ArmorThreshold_Task(501);
  uint8_t node = pending_node;
  assert(node && pending_value == 1000000 && armor_threshold_monitor.applied[node - 1] == 0);
  APP_ArmorThreshold_SetMotion(APP_MOTION_STILL, 502); settle(502);
  assert(armor_threshold_monitor.applied_mask == 15 && saves == before_saves);
  APP_ArmorThreshold_SetMotion(APP_MOTION_MOVING, 503); settle(503);
  assert(armor_threshold_monitor.applied[0] == 1000000);
  APP_ArmorThreshold_SetMotion(APP_MOTION_STILL, 504); settle(504);
  settle(1504); /* stale motion -> unknown/high */
  assert(armor_threshold_monitor.motion == APP_MOTION_UNKNOWN);
  assert(armor_threshold_monitor.applied[0] == 1000000);
  APP_ArmorThreshold_Invalidate(1); APP_ArmorThreshold_Task(1505); ack(1);
  assert(pending_node == 1 && !armor_threshold_monitor.applied[0]);
  APP_ArmorThreshold_Task(1605); APP_ArmorThreshold_Task(1705); APP_ArmorThreshold_Task(1805);
  assert(armor_threshold_monitor.failed_mask & 1);
  before = writes; APP_ArmorThreshold_Task(2804); assert(before == writes);
  APP_ArmorThreshold_Task(2805); ack(0); settle(2805);
  assert(armor_threshold_monitor.applied_mask == 15 && !armor_threshold_monitor.failed_mask);
  armor_enum_diag.nodes[1].acked = 0; settle(2806);
  assert(!(armor_threshold_monitor.applied_mask & 2));
  armor_enum_diag.nodes[1].acked = 1; settle(2807);
  assert(armor_threshold_monitor.applied_mask == 15);
  armor_enum_diag.nodes[2].uid[0] = 99; before = writes; settle(2808);
  assert(writes == before + 1 && armor_threshold_monitor.applied_mask == 15);
  assert(saves == before_saves);
  puts("P04 threshold manager: profiles, persistence, lost ACK reversal, retries, hotplug passed");
}
