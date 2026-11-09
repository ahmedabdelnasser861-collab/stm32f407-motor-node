# stm32f407-motor-node

CAN-controlled motor node on an **STM32F407G-DISC1** (STM32F407VGT6), built
with PlatformIO and the STM32Cube HAL.

> **Note:** this repository was rebuilt from scratch on 2026-11-09. The
> original Stage 1 bundle was lost, so the CAN identifiers, payloads and test
> numbering below belong to this rebuild and may differ from the earlier
> version.

## Status

| Stage | Scope | State |
|---|---|---|
| 1 | CAN node: heartbeat, command/ack protocol, bit-timing calculation, loopback self-test, SWO logging | Code done, unit tests pass. On the board (2026-11-09): flash, boot, clocks, bit timing, loopback self-test and fault handling pass (H-01 to H-06). **Bus tests H-06b to H-12 still need a transceiver and a USB-CAN adapter** (see [docs/TESTS.md](docs/TESTS.md)) |
| 2+ | Motor drive | Not started. In Stage 1 the speed setpoint is only stored and reported. |

## Hardware

| Signal | MCU pin | DISC1 location | Notes |
|---|---|---|---|
| CAN1_RX | PD0 (AF9) | header P2, pin 36 | internal pull-up enabled |
| CAN1_TX | PD1 (AF9) | header P2, pin 33 | |
| SWO | PB3 | ST-LINK CN2 pin 6 via SB12 | SB12 is closed by default |
| LED green | PD12 | LD4 | blinks at 1 Hz while running |
| LED orange | PD13 | LD3 | toggles on every command |
| LED red | PD14 | LD5 | fault state or any error flag set |
| LED blue | PD15 | LD6 | speed setpoint ≠ 0 |

The header pin numbers come from UM1472 Table 5. The board silkscreen also
labels every pin, so check against that.

PB8/PB9 are deliberately **not** used: PB9 is the I2C SDA line of the
on-board CS43L22 audio codec. PD0/PD1 have no board function.

**CAN transceiver:** the STM32 only provides logic-level TX/RX. Fit a 3.3 V
transceiver (e.g. SN65HVD230, or an MCP2562 with VIO = 3.3 V) between
PD0/PD1 and CANH/CANL. Terminate each end of the bus with 120 Ω.

**Clocks:** 8 MHz HSE → PLL → SYSCLK/HCLK 168 MHz, APB1 42 MHz (CAN clock),
APB2 84 MHz. If the HSE fails to start, the firmware falls back to the HSI
and logs `src=HSI(fallback)`.

## Toolchain

You need:

- **PlatformIO Core**, e.g. the copy installed by the VS Code extension at
  `~/.platformio/penv/bin/pio`. To put it on your PATH:
  `echo 'export PATH="$HOME/.platformio/penv/bin:$PATH"' >> ~/.zshrc`
- A host C compiler for the native tests. Apple Clang from the Xcode Command
  Line Tools is enough.
- `python3` (3.8+) for `tools/swo_decode.py`.
- OpenOCD for SWO capture:
  `pio pkg install -g -t platformio/tool-openocd`.

The first build downloads everything else: platform `ststm32`, the ARM GCC
toolchain and `framework-stm32cubef4`. Homebrew isn't required.

## Build, test, flash

```bash
pio test -e native          # unit tests for lib/canproto (host)
python3 tools/test_swo_decode.py   # unit tests for the SWO decoder
pio run                     # build firmware (env disco_f407vg)
pio run -t upload           # flash through the on-board ST-LINK
tools/swo_capture.sh 10     # reset the board, capture 10 s of SWO, decode
```

`tools/swo_capture.sh [seconds] [out.bin]` writes the raw stream to
`swo/*.bin` and the decoded text to the matching `.txt`. Set `NO_RESET=1` to
attach without resetting the board. You can also decode a file on its own with
`tools/swo_decode.py [--stats] [--all] [-p N] file.bin`.

Build-time options are set in `platformio.ini` (`[env] build_flags`):
`NODE_ID` (1–127, default 1) and `CAN_BITRATE` (default 500000).

## Boot sequence

1. Clock to 168 MHz, LEDs, SWO (TPIU NRZ at 2 Mbit/s, ITM port 0).
2. Log the banner, reset cause and clock frequencies.
3. Compute the bxCAN bit timing from PCLK1 and `CAN_BITRATE`, aiming for an
   87.5 % sample point. At 500 kbit/s this gives prescaler 6, BS1 11, BS2 2,
   SJW 1, sample point 85.7 %.
4. **Self-test** in silent-loopback mode. This needs no transceiver and puts
   nothing on the bus. A failure sets `ERR_SELFTEST` and the node goes to FAULT.
5. Switch to normal mode and send a heartbeat every 100 ms. A status line is
   logged every 5 s.

## CAN protocol (11-bit IDs, little-endian)

| Frame | ID | DLC | Payload |
|---|---|---|---|
| Command (host → node) | `0x200 + node` | 6 | `[0]` opcode, `[1]` reserved, `[2..5]` int32 arg |
| Ack (node → host) | `0x180 + node` | 6 | `[0]` opcode, `[1]` status, `[2..5]` int32 value |
| Heartbeat (node → host) | `0x700 + node` | 8 | `[0]` state, `[1]` error flags, `[2..3]` u16 sequence, `[4..7]` u32 uptime ms |

| Opcode | Meaning | Ack value |
|---|---|---|
| `0x01` PING | echo the arg | arg |
| `0x02` SET_SPEED | setpoint in rpm, \|arg\| ≤ 6000 | setpoint after the command |
| `0x03` STOP | setpoint = 0 | 0 |
| `0x04` CLEAR_FAULT | clear the latched faults, go to READY | 0 |

Status codes: `0` OK, `1` BAD_DLC, `2` BAD_OPCODE, `3` OUT_OF_RANGE, `4` FAULT.
States: `0` INIT, `1` READY, `2` RUNNING, `3` FAULT.
Error flags: `0x01` self-test failed (latched), `0x02` error-passive (live),
`0x04` bus-off seen (latched), `0x08` TX mailbox overflow (latched).
Self-test failure and bus-off force the FAULT state and a setpoint of 0, and
SET_SPEED is refused until CLEAR_FAULT. TX overflow is only reported and
doesn't change the state.

## Layout

```
platformio.ini
include/board.h          pins, LEDs, NODE_ID, CAN_BITRATE, SWO_BAUD
src/main.c               clocks, boot sequence, main loop
src/can_drv.[ch]         bxCAN CAN1 via HAL (polled)
src/swo_log.[ch]         TPIU/ITM setup + swo_log()
src/stm32f4xx_it.c       SysTick, fault handlers
lib/canproto/src/        hardware-independent protocol + bit timing (unit tested)
test/test_canproto/      Unity tests, run on the host
tools/swo_capture.sh     OpenOCD SWO capture
tools/swo_decode.py      ITM packet decoder (+ test_swo_decode.py)
docs/TESTS.md            unit and hardware test record
```
