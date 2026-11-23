# L431 Host Tests

Board-only FSK firmware and reproduction instructions: [fsk_bench](fsk_bench/README.md).
Measured reports and investigation records: [records](../records/README.md).

Current firmware is a CAN power slave. Protocol and the production dispatch test
command are in [电管 CAN 通信协议](../docs/电管CAN通信协议.md).
The tests cover query-only CAN behavior, per-channel telemetry, PDF status bytes,
parameter read/write/ACK, runtime power-control enable and existing protection rejection.
`test_power_can_integration.c` runs the production CAN dispatcher and power logic
together: ACK loss must not refill consumed energy or restart overcurrent timing.
It also checks failed-write replay, a fresh/wrapped sequence, output field limits
and CAN readiness changes. Build commands are in the protocol document above.
The enumeration tests below exercise retained legacy modules, not the current main loop.

## CAN transmit arbitration

```sh
gcc -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=undefined \
    -Itests/can_tx_stubs -IBsp tests/test_can_tx.c -o /tmp/l431_can_tx
/tmp/l431_can_tx
```

Runs the production BSP sender against modeled completion registers: all three mailboxes,
arbitration loss followed by success, TERR without retry, a shared 5ms budget across
repeated arbitration losses and tick wrap, and an unfinished transmission that is aborted.
It also calls Start/Poll separately: a pending poll returns immediately, a second
Start is rejected while active, and successful completion is counted only once.
The model supplies completion flags; it does not reproduce electrical CAN behavior.
Real bus comparisons and query/reply loss are recorded in
[发送仲裁优化](../../ESP32_INT_DET/records/can_master/CAN发送仲裁优化_20261112.md).

## Legacy Armor Enumeration Tests

Power telemetry CRC, 8N1/continuous-phase FSK, queue and scheduling tests are
documented in [功率双信道输出](../docs/功率双信道输出.md#构建与测试).
The DMA register model also covers simultaneous HT/TC flags, a DMA wrap during
period generation, deferred commits near a half boundary, and PRIMASK restoration.
It does not measure silicon DMA latency or emulate Flash read stalls. The Flash
journal test uses the BSP Flash interface with modeled failures and page rollover.

Run the production enumeration state machine with a stub CAN transmitter.
These are host tests, not board or CAN electrical validation.

From the L431PM directory on Linux/WSL:

```sh
gcc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -IApplication/Referee -IBsp tests/test_armor_enum.c \
    Application/Referee/app_armor_enum.c -o /tmp/l431_test_armor_enum
/tmp/l431_test_armor_enum
```

Covers zero through four boards, incremental assignment, stable UID slots,
periodic discovery, hot insertion, a missing middle slot, reinsertion, missing
ACKs, incomplete fragments and failed start transmissions.

The production CAN scheduler has an additional modeled-board integration test:

```sh
gcc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -IApplication/Referee -IBsp tests/test_armor_hotplug.c \
    -o /tmp/l431_test_armor_hotplug
/tmp/l431_test_armor_hotplug
```

The model clears each board's NodeID on the start broadcast and uses separate
announce delays. It verifies three-board startup, automatic fourth-board join,
middle-board removal and reinsertion, stable IDs and polling gaps under 300 ms
for healthy peers in this modeled traffic. It does not simulate all arbitration
collisions, electrical faults or real LEDs; physical timing remains unverified.

## Dual Power Protection

```sh
gcc -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=undefined \
    -Itests/power_switch_stubs -IBsp/Power tests/test_power_switch_gpio.c \
    Bsp/Power/bsp_power.c -o /tmp/l431_power_switch
/tmp/l431_power_switch
gcc -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=undefined \
    -IApplication/Power -IBsp -IBsp/Power tests/test_power_pdf.c \
    Bsp/Power/bsp_ina180.c -o /tmp/l431_power_pdf
/tmp/l431_power_pdf
gcc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -IApplication/Power -IBsp -IBsp/Power tests/test_power_dual.c \
    Bsp/Power/bsp_ina180.c -o /tmp/l431_test_power_dual
/tmp/l431_test_power_dual
```

The GPIO model checks production BSP initialization, active-low PC6/PB15 routing and independent
switching without changing PB14/PB13. This checks software pin mapping, not the PCB power path.
The PDF model checks the explicit 0.8 integration formula, mW/mJ precision, changing capacity,
no refill during a cut, the 6000 ms boundary, quarter-capacity recovery and retained manual OFF.
Default current limits are tested at 6 A on both channels; older 5 A cases set their threshold explicitly.

Checks independent trips, 199/200-sample boundary, timer reset, latch recovery,
watchdog boot, common ADC failure, duplicate/missing callbacks, paired reports,
debug command consumption/rejection and manual OFF during a retry countdown.
Uses production current conversion but
stubbed ADC/GPIO; physical channel mapping and calibrated current must be tested
on hardware.
