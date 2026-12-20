# L431 电源管理 CAN 从节点

接口与使用说明见 [docs 索引](docs/README.md)，实验报告、测试进度和故障排查见
[records 索引](records/README.md)，测试代码与复现步骤见 [tests](tests/README.md)。

## 当前角色与接口

ESP32 是裁判系统主控；L431 是电源管理从节点。新 CAN 协议以
[电管 CAN 通信协议](docs/电管CAN通信协议.md) 为准：标准 11 位 ID、500 kbit/s，
0x300 调试层、0x310 故障层、0x320 设备层、0x330 应用层，普通业务均由主控查询/设置后回复。

当前 L431 固件负责：

- 底盘与非底盘两路电流采样、电源输出和现有过流保护。
- 分路电压/平均电流/平均功率查询、PDF 两字节电管状态、能量信息。
- 分路功率、过流阈值、剩余缓冲、开关、过流清除和功率控制启用的设置/读回。
- PC1 数字 468000 baud 与 PC0 模拟 2FSK 4800 baud 输出；协议见
  [校内赛底盘功率通信协议](docs/校内赛底盘功率通信协议.md)，实现见
  [功率双信道输出](docs/功率双信道输出.md)。机器人状态由 ESP32 经 CAN 同步。

L431 不再运行旧装甲板枚举、枪管轮询、受击确认或 HP/比赛状态管理，也不初始化
USART2 比赛链路。旧模块源文件保留但不在当前主循环运行。
当前整车接口见[整车 CAN 通信协议](../docs/整车CAN通信协议.md)。已有 ESP32 与 L431 实板、模拟枪管与装甲板的联调记录，见[业务复验](../ESP32_INT_DET/records/can_master/补焊后业务复验_20261112.md)；该记录按当时固件和台架配置解读。

## 当前业务

PCB 的 AMMO 通道实际供底盘，GIMBAL 为非底盘输出；其余输出保持原状态。
默认两路正常上电开启。底盘暂按满血、满热量额度计算 `(20+30)/2=25 W`，启用 PDF
能量算法：最大缓冲 75 J、10 Hz 结算，按 PDF 显式公式以 0.8 倍功率差积分；
耗尽后断电 6 s，恢复到最大缓冲的四分之一。主控可通过 CAN 参数 0x07 下发实时 mW 限值。
非底盘不启用功率/缓冲断电，仅保留过流保护。

暂定底盘 6 A、非底盘 6 A，持续 200 ms 触发过流锁存；这是用户指定的暂定初值，
不是 PCB 载流额定值，也不代表四个 520 同时堵转受到了硬件短路级保护。
两路阈值可以经 CAN 参数 0x02 分别调整。所有参数仅 RAM 生效，复位恢复默认值。

25 W 是电管启动默认值；ESP32 根据比赛血量和剩余热量计算允许功率，经参数 `0x07` 下发 mW 值。双路输出使用 `0x33A/0x33B`，应急模式与启动同步使用参数 `0x08` 及 `0x331` 状态位。
无主控时本地采样、功率结算与 PC0/PC1 输出继续。

## 硬件

- MCU：`STM32L431RC`
- 正式时钟：外部 HSE 12 MHz，经 PLL /3 ×16 /2 得到 32 MHz；PC0 沿用该时钟，不使用未校准 HSI16。
- 电流检测：`INA180A2IDBVR`，增益 `50 V/V`
- 采样电阻：`4 mΩ`
- 底盘：`PC6` 低电平开启，`PA5 / ADC1_IN10` 采样
- GIMBAL：`PB15` 低电平开启，`PA6 / ADC1_IN11` 采样（沿用旧板采样映射，仍需负载实测确认）
- 每 1 ms 依次进行两次单通道转换，不合并两路电流；第二路换算沿用 INA180 增益 50、4 mΩ 分流电阻参数，需校验实板
- 电池电压按 `11.98 V` 计算
- 数字功率信道：`PC1 / LPUART1 TX`，`468000 8N1`；模拟功率信道：`PC0 / 2FSK`，`4800 baud`
- CAN1：500 kbit/s，PB8 RX / PB9 TX，只接收 0x300～0x33F 标准数据帧；接口见
  [电管 CAN 通信协议](docs/电管CAN通信协议.md)。
- USART2：PA2/PA3 旧 ESP32 比赛链路当前不初始化、不运行；历史帧见
  [L431PM_ESP32比赛状态协议](docs/legacy/L431PM_ESP32比赛状态协议.md)。

INA180 输出接近 3.3 V 时会饱和。功率超过约 `160 W` 后读数可能失真，理论约 `168 W` 以内可保证精度，尚未实测。

## 计算说明

ADC 使用 12 位结果：

```text
VOUT(mV) = ADC原始值 × 3300 / 4095
I(mA) = VOUT(mV) / (50 × 0.004 Ω) = VOUT(mV) × 5
P(W) = I(mA) × 11980 / 1000000
```

电流和功率每 `1 ms` 计算一次，即 `1 kHz`。每 `100` 个有效采样计算一次平均电流和平均功率；功率峰值取这 `100 ms` 内的最大瞬时功率。底盘功率/缓冲默认启用；非底盘只做过流保护。能量算法使用 mW/mJ，旧 W 显示字段不参与能量计算。

电流保护按每个有效采样判断，达到本路阈值（底盘 6 A、非底盘 6 A）后累计 `200` 个连续采样触发。低电流或缺失采样会打断连续过流计时；共用 ADC 连续失败达到配置阈值时关闭两路电源。

## Watch 调试变量

两路使用同一套结构：`power_monitor.channel[0]` 为底盘 PC6，`power_monitor.channel[1]` 为 GIMBAL PB15。

业务开关统一调用 `APP_Power_SetOutputState(POWER_CHANNEL_CHASSIS/POWER_CHANNEL_OTHER, POWER_SWITCH_ON/OFF)`。
该入口返回 1 表示执行、0 表示拒绝；沿用原有开机条件，不绕过故障逻辑。
底层 `BSP_Power_ChassisSet` / `BSP_Power_OtherSet` 只负责 PC6 / PB15 的低有效映射，业务层不直接写 GPIO。
`GIMBAL` 枚举及 `ForceChassis/ForceReserved` 等旧接口保留兼容，均指向同一套逻辑。
这里的 `switch_state` 是固件施加的输出状态，没有 MOS 后端电压反馈，不能作为负载实际得电的测量证明。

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

CAN 从节点调试观察 `power_can_diagnostics`：请求、回复、发送失败、格式错误计数和最后
主控请求 tick；底层收发计数见 `bsp_can_diagnostics`。USART2 旧比赛快照不再代表当前角色。

## 串口和工具

当前 PC1 数字功率输出为 468000 baud、8N1，PC0 为 4800 baud 的 2FSK 输出，
均为发送接口。帧格式和接收参数见 [校内赛底盘功率通信协议](docs/校内赛底盘功率通信协议.md)。
USART2（PA2/PA3）的旧配置仍保留源代码，但本版不初始化该链路。

[电管串口通信命令](docs/legacy/电管串口通信命令.md) 仅保留旧 ASCII 协议供查阅。
当前 PC0/PC1 不再接收 `PING`、`STA=ON` 或其它旧命令，也不输出旧版 `FIRE=ON/OFF` 文本。
`ARMOR=LIST` 等旧调试命令同样不再从这组引脚提供，节点信息可通过现有调试变量观察。

旧版 `tool/bluetooth_power_monitor.py` 与 `tool/plot_power_curve.py` 使用 ASCII 状态和日志格式，
不能直接接收当前双信道二进制帧；历史日志仍可用旧工具分析。
