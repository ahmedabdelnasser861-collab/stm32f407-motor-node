# stm32f407-motor-node

CAN-controlled motor node on an **STM32F407G-DISC1** (STM32F407VGT6), built
with PlatformIO, the STM32Cube HAL and **FreeRTOS V10.3.1**.

> **Note:** this repository was rebuilt from scratch on 2026-11-09. The
> original Stage 1 bundle was lost, so the CAN identifiers, payloads and test
> numbering below belong to this rebuild and may differ from the earlier
> version.

## Status

| Stage | Scope | State |
|---|---|---|
| 1 | CAN node, bare-metal super-loop (`0.1.0-stage1`, commit `bcedac7` on `main`) | Done. Board tests H-01 to H-06 pass |
| 1.5 | Same node on **FreeRTOS** (`0.2.0-rtos`, branch `stage1.5-freertos`): interrupt-driven CAN, tasks, watchdog supervision, simulated motor, on-board loopback test | Done. 18 unit tests, 9 RTOS board tests (R-xx) and 14 loopback tests (L-xx) pass. **Bus tests H-06b to H-12 still need a transceiver and a USB-CAN adapter** |
| 2 | Real motor drive (PWM, driver stage, speed feedback) | Not started. `lib/motorsim` stands in for the motor until then |

All results and evidence are in [docs/TESTS.md](docs/TESTS.md).

## Hardware

| Signal | MCU pin | DISC1 location | Notes |
|---|---|---|---|
| CAN1_RX | PD0 (AF9) | header P2, pin 36 | internal pull-up enabled |
| CAN1_TX | PD1 (AF9) | header P2, pin 33 | |
| SWO | PB3 | ST-LINK CN2 pin 6 via SB12 | SB12 is closed by default |
| LED green | PD12 | LD4 | blinks at 1 Hz (monitor task alive) |
| LED orange | PD13 | LD3 | toggles on every command |
| LED red | PD14 | LD5 | fault state or any error flag set |
| LED blue | PD15 | LD6 | motor (simulated) turning |

The header pin numbers come from UM1472 Table 5. The board silkscreen also
labels every pin, so check against that. PB8/PB9 are deliberately **not** used
for CAN: PB9 is the I2C SDA line of the on-board CS43L22 audio codec.

**CAN transceiver:** the STM32 only provides logic-level TX/RX. Fit a 3.3 V
transceiver (e.g. SN65HVD230, or an MCP2562 with VIO = 3.3 V) between PD0/PD1
and CANH/CANL. Terminate each end of the bus with 120 Ω. Without a
transceiver the node goes bus-off at once. That's expected: see H-06/R-07 in
the test record.

**Clocks:** 8 MHz HSE → PLL → 168 MHz CPU, APB1 42 MHz (CAN), APB2 84 MHz.
The FPU is enabled (`-mfloat-abi=hard`).

## FreeRTOS architecture

```
              CAN1 RX0 ISR ──queue──► can_rx (5) ──► canproto ──┐
                                          │                     │ replies
  motor (6) ◄── setpoint ── node state (mutex) ◄──┐             ▼
  1 kHz motorsim               ▲                  │      queue ──► can_tx (5) ──► mailboxes
                               │                  │                ▲
                     heartbeat (4) every 100 ms ──┘ HB + STATUS ───┘     CAN1 TX ISR: "mailbox free"
                     monitor (3)  every 10 ms: bus errors, LEDs, watchdog, 5 s report
                     log (1)      drains the log queue to SWO
                     IDLE (0)
```

| Task | Prio | Stack (words) | Job |
|---|---|---|---|
| `motor` | 6 | 256 | `vTaskDelayUntil` 1 ms. The simulated motor follows the setpoint at 2000 rpm/s |
| `can_rx` | 5 | 384 | Blocks on the RX queue filled by the CAN RX interrupt, handles commands, queues ACKs |
| `can_tx` | 5 | 384 | The only task that writes the CAN TX mailboxes. Sleeps on a notification from the TX interrupt when they're full |
| `heartbeat` | 4 | 384 | Every 100 ms: HEARTBEAT `0x701` and STATUS `0x281` |
| `monitor` | 3 | 640 | Every 10 ms: CAN error state, LEDs. Every 200 ms: watchdog check. Every 5 s: report |
| `log` | 1 | 384 | The only task writing to SWO, so logging never delays higher-priority work |

Design rules used:
- **One owner per resource:** only `can_tx` touches the TX mailboxes and only
  `log` writes SWO. Everyone else hands work over through queues.
- **Shared node state behind a mutex:** `node_mtx` has priority inheritance,
  so the motor task can't be blocked for long by a lower task holding it.
- **Interrupts only queue or notify:** the CAN ISRs run at NVIC priority 6, at
  or below `configMAX_SYSCALL_INTERRUPT_PRIORITY` (5), so they may use the
  `FromISR` APIs. Bus-off is counted in the status-change interrupt, because
  cycles can be 3.6 ms apart.
- **Time bases:** SysTick belongs to FreeRTOS (1 kHz). The HAL's own tick runs
  on TIM6 at NVIC priority 0, so `HAL_GetTick()` works before the scheduler
  starts and inside critical sections.
- **Watchdog supervision:** each supervised task sets its bit in an event
  group at least every 100 ms. The monitor refreshes the independent watchdog
  (IWDG, ~0.5 s) only when all bits are set, so a hung or starved task resets
  the chip. The next boot logs `reset cause: ... IWDG`.
- **Crash detection:** `configASSERT`, stack overflow checking (method 2) and
  the malloc-failed hook log a `FATAL ...` line, turn the red LED on and wait
  for the watchdog to reset the chip.
- **Visibility:** every 5 s the monitor logs node status, CAN error counters,
  dropped-frame counters and, per task, stack high-water mark and CPU %. CPU %
  comes from FreeRTOS run-time stats using the DWT cycle counter. It also logs
  heap and the measured heartbeat period.

Example report from the board (no transceiver, so the node is in FAULT):

```
[    5006] status state=FAULT set=0 act=0 err=0x0c hb_seq=50 cmds=0 bad=0
[    5006] can tec=0 rec=37 lec=5 boff=1341 txdrop=95 txqfull=0 rxdrop=0 logdrop=0
[    5006] task motor     prio=6 B stack_free=212/256 words cpu=  0.9%
[    5006] task can_tx    prio=5 B stack_free=234/384 words cpu=  0.0%
[    5006] task can_rx    prio=5 B stack_free=329/384 words cpu=  0.0%
[    5006] task heartbeat prio=4 B stack_free=331/384 words cpu=  0.0%
[    5006] task monitor   prio=3 X stack_free=464/640 words cpu=  0.1%
[    5006] task log       prio=1 R stack_free=202/384 words cpu=  0.1%
[    5006] task IDLE      prio=0 R stack_free=117/128 words cpu= 98.7%
[    5007] rtos cpu_load=1.3% heap_free=18336 heap_min=18336 hb_period=99986..100000 us
```

## Toolchain

- **PlatformIO Core**, e.g. `~/.platformio/penv/bin/pio` from the VS Code
  extension. To put it on your PATH:
  `echo 'export PATH="$HOME/.platformio/penv/bin:$PATH"' >> ~/.zshrc`
- A host C compiler for the native tests. Apple Clang from the Xcode Command
  Line Tools is enough.
- `python3` (3.8+) for `tools/swo_decode.py`.
- OpenOCD for SWO capture: `pio pkg install -g -t platformio/tool-openocd`.

The first build downloads platform `ststm32`, the ARM GCC toolchain and
`framework-stm32cubef4`. FreeRTOS comes from that framework package and is
compiled by `scripts/freertos.py`, which also enables the hardware FPU.
Homebrew isn't required.

## Build, test, flash

```bash
pio test -e native                      # 18 unit tests: canproto (U), motorsim (M)
python3 tools/test_swo_decode.py        # SWO decoder tests (S)
pio run                                 # firmware (env disco_f407vg)
pio run -t upload                       # flash through the on-board ST-LINK
tools/swo_capture.sh 10                 # reset, capture 10 s of SWO, decode
pio run -e disco_f407vg_looptest -t upload && tools/swo_capture.sh 12   # loopback test L-01..L-14
tools/rtos_hw_tests.sh                  # whole on-board suite (R + L), leaves the normal build flashed
```

`tools/swo_capture.sh [seconds] [out.bin]` writes the raw stream to
`swo/*.bin` and the decoded text to the matching `.txt`. Environment options:
- `NO_RESET=1` attaches without resetting the board.
- `INJECT_AT_MS` + `INJECT_CMD` run an OpenOCD command partway through the
  capture.

**Fault injection** (watchdog tests): write `g_debug_fault` while the board
runs. `1` makes the heartbeat task stop checking in. `2` triggers a failed
`configASSERT`. Get the address with `arm-none-eabi-nm` on `firmware.elf`;
`tools/rtos_hw_tests.sh` does this for you.

Build-time options in `platformio.ini`: `NODE_ID` (1–127, default 1) and
`CAN_BITRATE` (default 500000).

## Boot sequence

1. HAL init (tick on TIM6), clock to 168 MHz, LEDs, SWO.
2. Banner, reset cause, clock and FPU state.
3. bxCAN bit timing from PCLK1, targeting an 87.5 % sample point. At
   500 kbit/s: prescaler 6, BS1 11, BS2 2, SJW 1, 85.7 %.
4. Silent-loopback self-test. A failure starts the node in FAULT.
5. Open CAN in normal mode (silent loopback in the looptest build), create the
   queues, mutex, event group and tasks, start the IWDG and the scheduler.

## CAN protocol (11-bit IDs, little-endian)

| Frame | ID | DLC | Payload |
|---|---|---|---|
| Command (host → node) | `0x200 + node` | 6 | `[0]` opcode, `[1]` reserved, `[2..5]` int32 arg |
| Ack (node → host) | `0x180 + node` | 6 | `[0]` opcode, `[1]` status, `[2..5]` int32 value |
| Heartbeat (node → host) | `0x700 + node` | 8 | `[0]` state, `[1]` error flags, `[2..3]` u16 sequence, `[4..7]` u32 uptime ms |
| Status (node → host) | `0x280 + node` | 8 | `[0..3]` int32 setpoint rpm, `[4..7]` int32 actual rpm. Sent with every heartbeat |

| Opcode | Meaning | Ack value |
|---|---|---|
| `0x01` PING | echo the arg | arg |
| `0x02` SET_SPEED | setpoint in rpm, \|arg\| ≤ 6000 | setpoint after the command |
| `0x03` STOP | setpoint = 0 | 0 |
| `0x04` CLEAR_FAULT | clear latched faults, go to READY | 0 |

Status codes: `0` OK, `1` BAD_DLC, `2` BAD_OPCODE, `3` OUT_OF_RANGE, `4` FAULT.
States: `0` INIT, `1` READY, `2` RUNNING, `3` FAULT.
Error flags: `0x01` self-test failed (latched), `0x02` error-passive (live),
`0x04` bus-off seen (latched), `0x08` TX overflow (latched).

Self-test failure and bus-off force the FAULT state and a setpoint of 0, and
the simulated motor ramps down. SET_SPEED is refused until CLEAR_FAULT. TX
overflow is only reported and doesn't change the state.

## Layout

```
platformio.ini            envs: disco_f407vg, disco_f407vg_looptest, native
scripts/freertos.py       builds the FreeRTOS kernel (ARM_CM4F, heap_4), enables the FPU
include/board.h           pins, LEDs, NODE_ID, CAN_BITRATE, SWO_BAUD, FW_VERSION
include/FreeRTOSConfig.h  kernel configuration and interrupt priorities
src/main.c                clocks, boot sequence, hands over to app_start()
src/app.[ch]              tasks, queues, mutex, watchdog supervision, reports
src/looptest.c            scripted on-board loopback test (looptest build only)
src/can_drv.[ch]          bxCAN CAN1 via HAL: polled self-test, then interrupt-driven
src/log.[ch]              queued logging + log task, direct mode for boot and faults
src/swo.[ch]              TPIU/ITM setup and raw SWO output
src/rtos_port.c           HAL tick on TIM6, run-time stats counter, FreeRTOS hooks
src/stm32f4xx_it.c        fault handlers
lib/canproto/src/         protocol + bit timing (hardware-independent, unit tested)
lib/motorsim/src/         simulated motor (hardware-independent, unit tested)
test/test_canproto/       Unity tests U-01..U-13
test/test_motorsim/       Unity tests M-01..M-05
tools/swo_capture.sh      OpenOCD SWO capture (+ fault injection)
tools/swo_decode.py       ITM packet decoder (+ test_swo_decode.py)
tools/rtos_hw_tests.sh    runs all on-board RTOS tests and keeps the evidence
docs/TESTS.md             test record; evidence under docs/evidence/
```
