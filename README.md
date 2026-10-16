# L431 电源管理

## 三板联调位置与当前状态

本工程是比赛状态的权威端：维护 HP、存活状态、枪管热量、底盘平均功率和射击许可；它不直接联网，也不连接 Xbox 手柄。

```text
装甲板 ×4 ── CAN1 500 kbps ──> L431PM ── USART2 115200 ──> ESP32-S3 ── Wi-Fi ──> 服务器
枪管 ───────── CAN1 500 kbps ──>   │
                                      └── LPUART1 115200：主控命令与电源调试 ASCII 协议
```

当前代码已接入并在主循环调用：

- `Application/Referee/app_armor_enum.c`：四块装甲板 NodeID 枚举、分配和 ACK。
- `Application/Referee/app_referee_can.c`：枪管 `0x230/0x232`、装甲板动态业务 ID 的接收与 10 Hz 查询；枪管查询与装甲轮询错开；任一已分配装甲板持续离线会自动发起新一轮枚举。
- `Application/Referee/app_match.c`：每 100 ms 向 USART2 发比赛状态（含底盘供电状态）、转发攻击/脱战/受击等事件。上电默认进入可联调的准备模式：`HP=200`、存活、允许射击，受击扣血和 5 秒复活逻辑均有效；服务器 `GAME_START` 后切换为正式比赛，重置为 `HP=300` 并清除本场黄牌/判负。接受 ESP32 的开始、结束、设置 HP、黄牌处罚和通电/断电命令并回执。死亡/复活在 USART2 上等待 ESP32 ACK 后重传。黄牌每次扣 50 HP，第 3 次扣血后立即判负、断电且不再复活。
- `Bsp/bsp_uart2.c`：USART2 的中断收发队列，PA2=TX、PA3=RX、115200 8N1。

与 ESP32 的帧格式唯一依据是 [L431PM_ESP32比赛状态协议.md](docs/L431PM_ESP32比赛状态协议.md)。L431PM 是比赛数据的权威端：负责维护 HP、存活状态、比赛开始/结束状态、热量、功率和射击许可，并通过 USART2 主动发送给 ESP32。ESP32 不重新计算或覆盖这些比赛字段，只负责无线转发；服务器下发的比赛控制命令也由 ESP32 转发至 L431PM 执行。

装甲板 CAN 的协议唯一依据为 [Armor_Cmzy26_081/Docs/CAN_PROTOCOL.md](../Armor_Cmzy26_081/Docs/CAN_PROTOCOL.md)。不要在本工程重复定义装甲板 HIT 包，也不要把 ESP32 的 Wi-Fi 事务号透传到 CAN。

## 当前业务

PCB 的 `AMMO` 通道实际供底盘使用，`GIMBAL` 为第二路输出，串口简称 `RSV`。正常启动并完成 ADC 校准后两路打开，各自采集电流、统计功率、维护保护状态。

其余两路保持关闭。单路过流、功率保护只关闭对应输出；共用 ADC 采样链路异常时同时关闭两路。看门狗复位后两路保持关闭。

当前默认关闭功率限制和缓冲能量限制，代码保留；电流保护保持启用：

- 电流保护：每路独立 `5 A`，持续 `200 ms` 触发对应输出断电并锁存
- 功率限制：`28 W`，当前关闭
- 缓冲能量：`20 J`，当前关闭
- 功率保护断电：本路 `5 s` 后尝试恢复；过流不自动恢复

## 硬件

- MCU：`STM32L431RC`
- 电流检测：`INA180A2IDBVR`，增益 `50 V/V`
- 采样电阻：`4 mΩ`
- 底盘：`PC6` 低电平开启，`PA5 / ADC1_IN10` 采样
- GIMBAL：`PB15` 低电平开启，`PA6 / ADC1_IN11` 采样（沿用旧板采样映射，仍需负载实测确认）
- 每 1 ms 依次进行两次单通道转换，不合并两路电流；第二路换算沿用 INA180 增益 50、4 mΩ 分流电阻参数，需校验实板
- 电池电压按 `11.98 V` 计算
- 串口：`LPUART1`，`115200 8N1`
- CAN1：`500 kbps`，枪管协议见 [枪管CAN通信协议](docs/枪管CAN通信协议.md)；枪管和四块装甲板的 CAN 业务已在固件中启用，实际总线接线、终端电阻和设备上电状态须上车确认
- USART2：与 ESP32-S3 的比赛状态链路见 [L431PM_ESP32比赛状态协议](docs/L431PM_ESP32比赛状态协议.md)。

INA180 输出接近 3.3 V 时会饱和。功率超过约 `160 W` 后读数可能失真，理论约 `168 W` 以内可保证精度，尚未实测。

## 计算说明

ADC 使用 12 位结果：

```text
VOUT(mV) = ADC原始值 × 3300 / 4095
I(mA) = VOUT(mV) / (50 × 0.004 Ω) = VOUT(mV) × 5
P(W) = I(mA) × 11980 / 1000000
```

电流和功率每 `1 ms` 计算一次，即 `1 kHz`。每 `100` 个有效采样计算一次平均电流和平均功率；功率峰值取这 `100 ms` 内的最大瞬时功率。当前功率限制和缓冲限制关闭，因此仍会计算并上报功率，但不会因功率超限断电。

电流保护按每个有效采样判断，达到 `5 A` 后累计 `200` 个连续采样触发。低电流或缺失采样会打断连续过流计时；共用 ADC 连续失败达到配置阈值时关闭两路电源。

## Watch 调试变量

两路使用同一套结构：`power_monitor.channel[0]` 为底盘 PC6，`power_monitor.channel[1]` 为 GIMBAL PB15。

| Watch 表达式 | 含义 |
| --- | --- |
| `power_monitor.channel[0/1].adc_raw` | 对应路 ADC 原始值 |
| `power_monitor.channel[0/1].current_ma` | 瞬时电流，mA |
| `power_monitor.channel[0/1].current_avg_ma` | 窗口平均电流，mA |
| `power_monitor.channel[0/1].switch_state` | 实际输出状态：0 开，1 关 |
| `power_monitor.channel[0/1].overcurrent_active` | 本路过流锁存 |
| `power_monitor.adc_fault_active` | 共用采样故障 |
| `power_debug[0/1].command` | 写入调试命令：1 关，2 开，3 解除过流锁存 |
| `power_debug[0/1].accepted` | 最近命令是否执行成功 |
| `power_debug[0/1].sequence` | 已处理命令次数 |

表中的 `0/1` 表示选一个数组下标，不是可直接输入的表达式。暂停后写入 `command` 再继续运行，主循环执行并将命令清零。解除过流锁存要求有效采样且电流低于本路阈值，解除后仍需另发开机命令。开机命令不绕过保护；ADC 故障不能由调试命令清除。观察字段不作为控制入口，不要直接修改 `switch_state`。

CPU 停在断点时采样和软件保护也停止，MOS 保持暂停前状态；带负载调试应先关对应输出。CAN 计数统一观察 `bsp_can_diagnostics`，跨复位追踪观察 `bsp_can_trace`；原 `CAN_*` 镜像变量与 `g_dbg_*` 别名已删除。协议兼容快照仍使用旧字段名，比赛射击许可由比赛模块独立管理。

功率、电流均使用整数运算，显示值会向下取整。功率计算使用固定 `11.98 V`，硬件没有母线电压采样，因此不会反映电池实时电压变化。

MCU 复位或失电时，硬件上拉使底盘电源关闭。固件启用独立 IWDG，主循环异常时复位。

CAN 已启用：支持 `0~4` 块装甲板自动检测和运行中接入。完整 UID 到达后逐板分配并立即轮询，不等待整组结束；已有 UID 保留 NodeID，空槽可能不连续。收集窗口 `2500 ms`，不足四块时结束后等待 `5000 ms` 再扫描，满四块停止扫描，通信超时后继续发现。每 `100 ms` 查询枪管，每 `25 ms` 查询下一有效装甲槽；各板通信 `1000 ms` 超时独立离线，枚举不统一清零健康位。现有装甲板收到广播会清除 NodeID，不能保证物理通信无间隙。三类节点为 `500 kbps / 87.5%` 采样点。同 UID 受击去重历史保留，重启帧或新 UID 清除去重。`ARMOR=LIST` 返回候选、分配、在线数量和逐板信息；`armor_enum_diag.active_count` 是有效槽数，不是最大 NodeID。

## 串口和工具

串口命令见 [电管串口通信命令](docs/电管串口通信命令.md)。LPUART1 上的 `STA=ON` 只控制电源 ASCII 状态输出；比赛业务链路使用 USART2，`APP_Match_Task()` 正常运行时固定每 100 ms 发送一次 12 字节二进制状态帧（含枪管与 NodeID 1~4 装甲板在线位图），并按事件产生 4 字节事件帧。USART2 不使用旧 ASCII 命令格式。LPUART1 会向主控输出比赛射击许可 `FIRE=ON/OFF`：准备模式或正式比赛中，存活且未因第三张黄牌判负时为 `ON`；比赛结束、死亡或判负时为 `OFF`。它与底盘通断电无关，主控负责最终执行逻辑。发送 `PING` 返回 `PONG` 属于 LPUART1 调试链路。

LPUART1（PC0/PC1）和 USART2（PA2/PA3）均为 `115200 8N1`。

Python 工具使用 Conda `py310`：

```powershell
conda run -n py310 python -m pip install -r tool\requirements.txt
conda run -n py310 python tool\bluetooth_power_monitor.py
```

`bluetooth_power_monitor.py` 用于蓝牙实时查看和记录，先配对 `JDY-31-SPP`，再选择蓝牙 COM 口并点击开始。

`plot_power_curve.py` 用于根据日志绘制功率、电流和缓冲曲线：

```powershell
conda run -n py310 python tool\plot_power_curve.py tool\log\realtime_log_YYYYMMDDHHMMSS.txt
```
