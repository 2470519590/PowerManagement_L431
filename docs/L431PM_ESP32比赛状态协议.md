# L431PM 与 ESP32-S3 比赛状态协议

## 复活审批升级

复活规则按比赛阶段区分：200 HP 准备模式仍保留死亡满 5 秒自动复活，
不需要服务器审批；正式比赛取消自动复活，死亡满 5 秒后由 L431 发送
`B8 8B sequence CRC` 复活请求。ESP32 将请求持久化后回复
`E8 8E sequence CRC`，并通过 UDP `0x0D` 上报服务器。

服务器人工确认后，通过 UDP `0x89` 批准对应请求，ESP32 转发
`C7 7C request_tx[4] sequence[2] CRC`（9 字节），L431 回复
`D7 7D request_tx[4] result CRC`（8 字节）。仅当前正式比赛、未判负、
死亡且请求序号匹配时才恢复 300 HP；正式死亡时 SET_HP 非零拒绝。

网络档位同步使用 `C8 8C transaction[4] profile[2] CRC`（9 字节），
回执 `D8 8D transaction[4] result CRC`。profile=0/1/2 分别要求枪管
自动灯效、全灭、全绿；CAN 采用现有 0x233/0x234，L431 异步重试至 ACK。
完整 UDP、手势及配置说明见
[复活审批与三组WiFi协议](../../ESP32_INT_DET/docs/复活审批与三组WiFi协议.md)。
本节是正式比赛复活规则的唯一有效说明；正式比赛不得使用 5 秒自动复活。

USART2：`115200, 8N1`，无硬件流控。L431 为 PA2 TX、PA3 RX；ESP32-S3 为 GPIO18 RX、GPIO17 TX，交叉连接并共地。该链路是二进制协议，不使用 LPUART1 的 ASCII 命令。

CRC 为 CRC-8/ATM：poly `0x07`、init `0x00`、RefIn/RefOut=false、xorout `0x00`。所有多字节数值小端。接收端以连续两字节帧头同步；CRC 失败只丢弃当前候选帧。

## L431 → ESP32

状态帧每 100 ms 自动发送，长度 12 字节：

| 字节 | 内容 |
|---:|---|
| 0~1 | `A5 5A` |
| 2 | sequence |
| 3 | bit0=alive，bit1=shoot_enabled，bit2=power_on（底盘供电输出已打开） |
| 4~5 | HP，`uint16_t` |
| 6~7 | 枪管 heat，`uint16_t` |
| 8~9 | 底盘平均功率 W，`uint16_t` 饱和至 65535 |
| 10 | 设备在线位图：bit0=枪管，bit1~4=装甲板 NodeID 1~4；逐槽判定，枚举状态不统一清零；缺失槽为 0，槽位可能不连续 |
| 11 | CRC-8，覆盖 Byte0~10 |

`shoot_enabled` 是比赛射击许可：准备模式或正式比赛中，机器人存活且未判负时为 1。它与 `power_on` 完全独立；`power_on` 只反映底盘供电输出是否打开。

枪管每 100 ms 被查询一次；装甲板每 25 ms 查询下一有效槽，单板周期 N×25 ms。L431 在连续 1000 ms 未收到有效回复后清除该槽在线状态，不撤销其他槽位。完整 UID 分配 ACK 后立即恢复轮询，不等待整轮结束；不足四块时持续周期扫描，新接入板自动加入。即使 CAN 回复到达，`BOOT`、`FAULT`、`COMM_LOST`、`ID_SETUP` 或 `ID_CONFLICT` 仍不视为受击可用；仅 `NORMAL` 和 `HIT` 置位。统计 bit1~4 置位数量得到受击可用数；有效分配数读取 `armor_enum_diag.active_count` 或 `ARMOR=LIST`。现有板收到枚举广播会短暂清除自身 NodeID，L431 无法在不改板协议的情况下保证无通信间隙。

异步事件均为 4 字节：事件头两字节、sequence、CRC-8。`B1 1B`=进入战斗、`B2 2B`=受击、`B3 3B`=死亡、`B4 4B`=复活、`B5 5B`=允许射击、`B6 6B`=禁止射击、`B7 7B`=脱离战斗、`B8 8B`=正式比赛复活请求。

`B1/B7` 表示战斗状态切换：累计有效射击数增长时仅在未战斗状态发送一次 `B1`；最后一次有效射击后连续 `800 ms` 未再增长时发送一次 `B7`。`B5/B6` 只在比赛射击许可改变时产生，条件与状态帧的 `shoot_enabled` 完全相同，不由底盘通断电产生。受击和射击许可事件为单发；若单发事件丢失，接收端以后续 10 Hz 状态帧为准。死亡、复活和正式比赛复活请求为 UART 可靠事件：L431 保留原 `sequence` 重发，直到收到 ESP32 的事件 ACK。首次发送后每 `100 ms` 重发两次，之后每 `1000 ms` 重发；ESP32 只有将对应 UDP 可靠事件写入 NVS 后才回复 ACK。因此 ESP32 重启后，L431 重发同一事件不会创建新的 UDP 事务。

## ESP32 → L431

| 命令 | 帧 | 长度 | 回执 |
|---|---|---:|---|
| 比赛开始 | `C1 1C + transaction_id[4] + CRC` | 7 | `D1 1D + transaction_id[4] + result + CRC` |
| 比赛结束 | `C2 2C + transaction_id[4] + CRC` | 7 | `D2 2D + transaction_id[4] + result + CRC` |
| 设置 HP | `C3 3C + transaction_id[4] + hp[2] + CRC` | 9 | `D3 3D + transaction_id[4] + result + CRC` |
| 黄牌处罚 | `C4 4C + transaction_id[4] + CRC` | 7 | `D4 4D + transaction_id[4] + result + CRC` |
| 强制断电 | `C5 5C + transaction_id[4] + CRC` | 7 | `D5 5D + transaction_id[4] + result + CRC` |
| 请求通电 | `C6 6C + transaction_id[4] + CRC` | 7 | `D6 6D + transaction_id[4] + result + CRC` |
| 复活批准 | `C7 7C + request_tx[4] + sequence[2] + CRC` | 9 | `D7 7D + request_tx[4] + result + CRC` |
| 网络档位同步 | `C8 8C + transaction_id[4] + profile[2] + CRC` | 9 | `D8 8D + transaction_id[4] + result + CRC` |

ESP32 对可靠 UART 事件的确认帧同为 4 字节：

| 确认对象 | 帧 |
|---|---|
| 死亡 `B3 3B` | `E3 3E + sequence + CRC` |
| 复活 `B4 4B` | `E4 4E + sequence + CRC` |
| 复活请求 `B8 8B` | `E8 8E + sequence + CRC` |

`result`：0=成功，1=不允许，2=失败。相同命令和 transaction_id 重复到达时不重复执行，只重发原回执。设备上电默认进入准备模式，L431PM 自行设置 `HP=200、alive=1`；准备模式已经启用受击扣血、死亡、5 秒自动复活和射击许可，便于没有服务器时联调。准备模式中的 `SET_HP` 合法范围是 `0~200`。服务器发送比赛开始后，L431PM 自行切换为正式比赛，设置 `HP=300、alive=1`，清除本场黄牌和判负状态；正式比赛中的 `SET_HP` 合法范围是 `0~300`。正式比赛 HP 归零后停止战斗并等待 5 秒，随后只发送一次 `B8` 复活请求；服务器必须针对该请求批准，ESP32 才转发 `C7`。L431PM 仅在正式比赛、未判负、当前死亡且 `sequence` 匹配时恢复 300 HP；未收到批准时不会自动复活。每次有效受击扣 20。黄牌处罚由服务器每次发送一条 `C4` 命令：本场第 1、2 次各扣 50 HP，第 3 次直接判负并不再自动复活。黄牌计数、HP 扣除、复活和判负均由 L431PM 执行，ESP32 只转发命令。

`C5` 只关闭底盘/弹道供电输出，不关闭 L431PM；`C6` 请求恢复底盘供电，是否允许由电源保护条件决定。两条命令都必须返回对应 ACK。状态帧的 `power_on` 由 `power_monitor.switch_chassis` 解算后放入 bit2，ESP32 原样转发到 UDP 状态帧。
