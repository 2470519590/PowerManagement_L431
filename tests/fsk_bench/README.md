# 方波 2FSK 业务帧发送测试

此目录是独立测试入口，沿用 **PC0** 方波输出，接 ESP32 GPIO17 输入。
只复用 ESP32 原串口的 GPIO17，L431 不改到 USART2 引脚。
不在正式主循环中注入模拟数据；测试和正式固件均输出 PC0。

接收工程、接线顺序、周期/负载定义、构建命令和错误统计见：
[ESP32 独立解调测试](../../../ESP32_INT_DET/tests/fsk_receiver/README.md)。

在 L431PM 目录构建：

```powershell
New-Item -ItemType Directory -Force build\fsk_bench | Out-Null
& E:\GnuWin32\bin\make.exe -f tests/fsk_bench/Makefile -j4 GCC_PATH=E:/STM32CubeCLT_1.21.0/GNU-tools-for-STM32/bin all
```

产物：`build/fsk_bench/L431_FSK_BENCH.hex`。与正式 `build/L431PM.hex` 分开。
先烧 ESP32 接收固件，再接 PC0 → GPIO17；旧 ESP32 GPIO17 是 TX，不可与 PC0 同时输出。
测试时去掉功率负载。测试入口只初始化时钟、板级 GPIO 和 FSK，不运行电源应用。

调试观察 `fsk_bench_tx`：生成帧数、队列失败次数、快速报文索引、状态报文索引。
底层波形观察 `power_link_diagnostics`，不会自动清除错误计数。

恢复正式程序时，使用原构建/烧录 task 即可。不要把测试镜像作为正式电管固件使用。

## 稳定性基线

### 内部时钟对照镜像

`Makefile.hsi` 生成 `build/fsk_hsi/L431_FSK_HSI.hex`，仅替换独立测试入口的时钟函数：
HSI16 出厂校准，PLL /4 ×16 /2，标称 32 MHz。不启用 HSE/LSE 频率校准，不做载波补偿，
不改变 PC0、业务帧、4800 baud 或 ESP32 接收门限。正式 `Core/Src/main.c` 时钟配置保持不变。

```powershell
New-Item -ItemType Directory -Force build/fsk_hsi | Out-Null
& E:/GnuWin32/bin/make.exe -f tests/fsk_bench/Makefile.hsi -j4 GCC_PATH=E:/STM32CubeCLT_1.21.0/GNU-tools-for-STM32/bin all
```

切换发送镜像后重启 ESP32 测试接收程序，避免跨发送端复位继续累计测试负载索引错误。
采集使用 `capture_stability.py --clock HSI16 --sender-bin L431PM/build/fsk_hsi/L431_FSK_HSI.bin`，
其余参数与 HSE 基线一致。原始数据和报告应另建 `2026-11-09_HSI16_2FSK` 主题目录。
编译成功不代表已经烧录或完成内部时钟实板测试。

[2026-11-09 内部 HSI16 对照报告](../../records/2026-11-09_HSI16_2FSK/报告.md)：
已完成同接收器、同负载的 600 秒实板测试；数据、限制及恢复状态以该记录为准。

[2026-11-08 外部晶振 2FSK 稳定性报告](../../records/2026-11-08_HSE_2FSK/报告.md)：
600 秒、18600 帧，业务数据完整；记录到一次异常周期事件，严格波形基线未全部通过。
报告目录包含独立 HTML、统计图和可复核的 CSV。原始采集日志位于 `build/fsk_stability_20261108/`。

## J-Link 内存取证

`Makefile.trace` 生成独立 `build/fsk_trace/L431_FSK_TRACE.hex`，仅诊断构建定义
`POWER_LINK_TRACE`；普通构建不编译观测调用。启动 5 秒后开始记录，默认 125 秒时结束记录，
保留 RAM，发送继续。记录区间不连接 SWD，结束后用 J-Link `savebin` 导出 `fsk_trace`。
地址和长度必须从本次 ELF 的 `nm -S` 输出获取，不能沿用其他镜像地址。

```powershell
New-Item -ItemType Directory -Force build/fsk_trace | Out-Null
& E:/GnuWin32/bin/make.exe -f tests/fsk_bench/Makefile.trace -j4 GCC_PATH=E:/STM32CubeCLT_1.21.0/GNU-tools-for-STM32/bin all
python tests/fsk_bench/decode_trace.py build/fsk_trace/本轮快照.bin
```

`fsk_trace.before/after` 是固件在区间内自行保存的计数，J-Link 稍后读取不会改变这份结果。
耗时由 DWT 周期计数器测量，包含被更高优先级中断抢占的时间。异常事件记录 DMA 状态、
CNDTR、TIM2 CNT/ARR 等；不重启输出、不清错误、不改变原有提交决策。
最大耗时只是本次观测值，不是所有负载下的最坏时间证明。

默认不轮询 PC0。可选 `TRACE_POLL=1` 需单独干净构建目录或重新编译全部受影响对象。
该轮询会因 DMA ISR 和原有短时关中断而漏采；轮询所得长短间隔不能直接等价为实际脉宽。
它也无法证明 PC0 每个边沿、电气幅度及外部接收器看到的信号均正常。

可用 `TRACE_END_MS=605000` 记录 600 秒。v2 RAM 结构增加生成器半周期的数量、最小值、最大值，
测的是写入待提交数组的时间参数，不是 PC0 电气波形。DWT 是 32 位计数器，32 MHz 时
约 134.2 秒回绕；短函数耗时用无符号差值，长测的起止时间使用 HAL 毫秒计数。
事件中的绝对 cycle 值可能回绕，不能独立当作整个长测的绝对时间。

### PC0 自身边沿观察（EXTI）

`Makefile.edge` 构建独立 `build/fsk_edge/L431_FSK_EDGE.hex`。PC0 保持推挽输出，
仅将 EXTI0 选到 PC0，上升沿触发优先级 1 的诊断 IRQ。当前上下文版本记录 5～65 秒，
之后关闭该诊断 IRQ，发送继续；使用 J-Link 导出 `fsk_edge_trace` 和 `fsk_trace`。

EXTI 没有硬件时间戳，DWT 记录的是 ISR 进入时间，不能等同于引脚边沿时间。
原驱动复制半缓冲区时会屏蔽 IRQ，多次边沿可能合并。所有 IRQ 保留总计数；
跨越该屏蔽区间、或者任一端 TIM2 CNT 大于 100 的间隔，单独计为观察盲区/延迟样本。
其他可见间隔若小于 950 或大于 1200 个 CPU 计数，累计异常并保留前 32 个现场。
以上阈值仅分类诊断数据，不改发送、解调或错误恢复行为，不能隐藏被分类的样本。
这些诊断类别不是完整波形合格标准，也不能排除盲区内发生的毛刺。
已观察到屏蔽结束后的边界样本未被完全隔离，故 `short_visible` 不能直接作为真实毛刺数。
当前结构另外保留前 4 次 IRQ 上下文，详见报告的《JLink排查》。

```powershell
New-Item -ItemType Directory -Force build/fsk_edge | Out-Null
& E:/GnuWin32/bin/make.exe -f tests/fsk_bench/Makefile.edge -j4 GCC_PATH=E:/STM32CubeCLT_1.21.0/GNU-tools-for-STM32/bin all
python tests/fsk_bench/decode_edge_trace.py build/fsk_edge/边沿快照.bin
python tests/fsk_bench/decode_trace.py build/fsk_edge/驱动快照.bin
```

仍需按本次 ELF 取出两个结构地址和大小。先退出 SWD，让固件自行运行封存后再读；
若 `finished=0`，该次读取会污染未完成区间，不能计为无调试访问测试。
