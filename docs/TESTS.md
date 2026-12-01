# Test record

Node under test: `NODE_ID=1`, `CAN_BITRATE=500000`. Frames are written as
`ID [data bytes in hex]`.

| Firmware | What | Tests |
|---|---|---|
| `0.1.0-stage1` | Bare-metal super-loop (commit `bcedac7`) | U, S, B-01, H |
| `0.2.0-rtos` | FreeRTOS V10.3.1, Stage 1.5 (branch `stage1.5-freertos`) | U, M, S, B-02, R, L; H-07..H-12 still open |

## Unit tests (host)

Run with `pio test -e native` (U-xx, M-xx) and `python3 tools/test_swo_decode.py` (S-xx).
All rows were re-run on 2026-11-09 against `0.2.0-rtos`: 18 C tests and 4 Python tests passed.

| ID | What | Result | Date |
|---|---|---|---|
| U-01 | Node ID range 1..127, identifier layout (0x201 / 0x181 / 0x77F) | PASS | 2026-11-09 |
| U-02 | Little-endian u16/u32 packing round trip | PASS | 2026-11-09 |
| U-03 | Heartbeat layout, error flags, sequence wraps 0xFFFF → 0 | PASS | 2026-11-09 |
| U-04 | PING echoes its argument | PASS | 2026-11-09 |
| U-05 | SET_SPEED within limits → RUNNING; STOP → READY | PASS | 2026-11-09 |
| U-06 | SET_SPEED out of range rejected, previous setpoint kept | PASS | 2026-11-09 |
| U-07 | Wrong DLC → BAD_DLC, unknown opcode → BAD_OPCODE | PASS | 2026-11-09 |
| U-08 | Other node IDs, extended IDs and remote frames ignored | PASS | 2026-11-09 |
| U-09 | Latched fault blocks SET_SPEED until CLEAR_FAULT; PASSIVE survives the clear | PASS | 2026-11-09 |
| U-10 | `canp_node_start` keeps a FAULT raised before CAN came up | PASS | 2026-11-09 |
| U-11 | Bit timing at 42 MHz: 500k → 6/11/2, 1M → 3/11/2, 250k → 21/6/1, 125k → 21/13/2, all exact | PASS | 2026-11-09 |
| U-12 | Impossible bit timings rejected (inexact, prescaler > 1024, zero input) | PASS | 2026-11-09 |
| U-13 | STATUS frame `0x281`: setpoint and actual speed, signed little-endian | PASS | 2026-11-09 |
| M-01 | Motor model starts at rest and stays there with setpoint 0 | PASS | 2026-11-09 |
| M-02 | 0 → 1500 rpm at 2000 rpm/s takes exactly 750 ms, then holds | PASS | 2026-11-09 |
| M-03 | Reversal 1500 → −1500 takes 1500 ms through 0 | PASS | 2026-11-09 |
| M-04 | Huge time step lands on target without overflow; dt = 0 changes nothing | PASS | 2026-11-09 |
| M-05 | Sub-rpm increments accumulate; invalid acceleration clamped | PASS | 2026-11-09 |
| S-01 | ITM 1-byte packets on port 0 reassemble text, sync detected | PASS | 2026-11-09 |
| S-02 | 2/4-byte packets keep byte order; ports kept separate | PASS | 2026-11-09 |
| S-03 | Timestamp, overflow, extension and hardware packets skipped | PASS | 2026-11-09 |
| S-04 | Truncated trailing packet handled | PASS | 2026-11-09 |
| B-01 | `0.1.0` builds without warnings in project code (10 988 B flash, 236 B RAM) | PASS | 2026-11-09 |
| B-02 | `0.2.0-rtos` builds without warnings in project code: `disco_f407vg` 22 964 B flash / 34 004 B RAM (32 KB of it is the FreeRTOS heap); `disco_f407vg_looptest` 25 556 B / 34 016 B. Every object compiled with `-mfloat-abi=hard`, and 8 FreeRTOS kernel objects linked | PASS | 2026-11-09 |

## FreeRTOS on-board tests (STM32F407G-DISC1, board on USB only)

Run all of them with `tools/rtos_hw_tests.sh`. It flashes, captures, injects
faults, runs the loopback build and restores the normal build. Evidence is in
[evidence/rtos_20261109/](evidence/rtos_20261109/).

| ID | What | Expected | Result | Date | Notes / evidence |
|---|---|---|---|---|---|
| R-01 | Flash `0.2.0-rtos` | `** Verified OK **` | PASS | 2026-11-09 | [upload_normal.log](evidence/rtos_20261109/upload_normal.log) |
| R-02 | Boot into the scheduler | Banner `fw 0.2.0-rtos ... FreeRTOS V10.3.1`, `fpu=on`, self-test PASS, `rtos: 6 tasks created`, no FATAL | PASS | 2026-11-09 | Scheduler starts 5 ms after reset with 18 960 B of heap free. [r_boot.txt](evidence/rtos_20261109/r_boot.txt) |
| R-03 | All tasks alive, stack margins | Every task listed in the 5 s report; each has ≥ 25 % stack free; no watchdog reset over 11 s | PASS | 2026-11-09 | Free / size in words: motor 212/256, can_tx 234/384, can_rx 329/384, heartbeat 331/384, monitor 464/640, log 202/384, IDLE 117/128. Smallest margin 53 % (log) |
| R-04 | CPU load | < 10 % | PASS | 2026-11-09 | 1.3 % and 1.5 % in the two windows. The motor task (1 kHz) uses 0.9 % |
| R-05 | Heartbeat period (`vTaskDelayUntil`, measured with the DWT cycle counter) | 100 ms ± 1 ms | PASS | 2026-11-09 | 99 986–100 000 µs and 99 999–100 000 µs; worst jitter 14 µs |
| R-06 | Heap stable, no leaks | `heap_free` identical between reports, `heap_min` = `heap_free` | PASS | 2026-11-09 | 18 336 B at 5 s and at 10 s |
| R-07 | Bus-off with no transceiver (same setup as H-06) | `state=FAULT err=0x0c`; bus-off count matches bare-metal H-06 (1341 at 5 s) | PASS (2nd run) | 2026-11-09 | **Run 1 FAIL:** the bus-off count was only 110 at 5 s. The monitor task polled ESR every 10 ms, but bus-off cycles are ~3.6 ms apart, so most were missed. Fixed by counting in the CAN status-change interrupt (`CAN1_SCE_IRQHandler` → `HAL_CAN_ErrorCallback`). **Run 2:** 1341 at 5 s and 2709 at 10 s (273–274/s), identical to bare-metal. `logdrop=0 rxdrop=0` |
| R-08 | Watchdog: a task stops checking in | Monitor reports the missing task within 200 ms, stops refreshing the IWDG, chip resets, next boot shows `reset cause: ... IWDG` | PASS | 2026-11-09 | `mww g_debug_fault 1` at 3 s. `[3206] debug: fault 1`, then `[3406] watchdog: no check-in from heartbeat`, then reboot with `reset cause: PIN IWDG`. [r_wdg_hang.txt](evidence/rtos_20261109/r_wdg_hang.txt) |
| R-09 | `configASSERT` failure | `FATAL assert failed <file>:<line>`, then IWDG reset | PASS | 2026-11-09 | `[3226] FATAL assert failed src/app.c:240`, then reboot with `reset cause: PIN IWDG`. [r_wdg_assert.txt](evidence/rtos_20261109/r_wdg_assert.txt) |

### Loopback test build (`pio run -e disco_f407vg_looptest -t upload`)

CAN stays in **silent loopback**: the node receives its own frames and drives
nothing onto the bus. The `looptest` task plays the host and checks the node's
replies through the real bxCAN hardware, filter, interrupts and FIFO.
Evidence: [l_looptest.txt](evidence/rtos_20261109/l_looptest.txt). Result:
**14/14 PASS** on 2026-11-09.

| ID | Sent / done | Expected | Observed | Result |
|---|---|---|---|---|
| L-01 | `0x201 [01 00 78 56 34 12]` PING | `0x181 [01 00 78 56 34 12]` | same | PASS |
| L-02 | `0x201 [02 00 DC 05 00 00]` SET_SPEED 1500 | `0x181 [02 00 DC 05 00 00]` | same | PASS |
| L-03 | follow STATUS `0x281` | actual speed ramps up and reaches 1500 after 650–950 ms (model: 750 ms; STATUS every 100 ms) | 799 ms, intermediate values seen | PASS |
| L-04 | SET_SPEED 7000 | `0x181 [02 03 DC 05 00 00]` | same | PASS |
| L-05 | STOP | `0x181 [03 00 00 00 00 00]` | same | PASS |
| L-06 | follow STATUS | ramps down to 0 in 650–950 ms | 799 ms | PASS |
| L-07 | listen to `0x701` for 1 s | 9–11 frames, state READY, no errors, sequence +1, uptime +100 ms | 10 frames, 0 bad, step 100..100 ms | PASS |
| L-08 | PING with DLC 2 | `0x181 [01 01 00 00 00 00]` (BAD_DLC) | same | PASS |
| L-09 | opcode 0x7E | `0x181 [7E 02 00 00 00 00]` (BAD_OPCODE) | same | PASS |
| L-10 | PING to node 2 (`0x202`) | no ACK | none in 150 ms | PASS |
| L-11 | inject `ERR_BUS_OFF` | next heartbeat `[0]=03 [1]=04` | `03 04` | PASS |
| L-12 | SET_SPEED 100 while FAULT | `0x181 [02 04 00 00 00 00]` | same | PASS |
| L-13 | CLEAR_FAULT | `0x181 [04 00 00 00 00 00]` | same | PASS |
| L-14 | next heartbeat | `[0]=01 [1]=00` | `01 00` | PASS |

The loopback tests cover the command and response logic of H-07 to H-11 on
the board itself. They don't replace the H-xx bus tests: they can't show
that the transceiver wiring works, that bit timing matches another node, or
how the node behaves with ACK errors and a physical short (H-06b, H-12).

## Stage 1 hardware tests (bare-metal `0.1.0-stage1`, kept for history)

Setup A needs only the board on USB. Setup B adds a 3.3 V transceiver on
PD0/PD1, a 120 Ω terminated bus, and a USB-CAN adapter on the host at 500 kbit/s.
H-07 to H-12 are still open. Run them against `0.2.0-rtos`, which also sends
STATUS `0x281` every 100 ms and logs commands as `cmd PING(0x01) ...` and
bus-off as `can: bus-off +N (total M) -> FAULT`.

| ID | Setup | Procedure | Expected | Result | Date | Notes |
|---|---|---|---|---|---|---|
| H-01 | A | `pio run -t upload` | OpenOCD reports `** Verified OK **`, board resets | PASS | 2026-11-09 | ST-LINK V2J37M26 (0483:374B), target 2.90 V, `Verified OK`. [evidence/h01_upload_20261109.log](evidence/h01_upload_20261109.log) |
| H-02 | A | Watch the LEDs after reset | Green blinks at 1 Hz. With no transceiver, red turns on almost at once (bus-off, see H-06) | PASS | 2026-11-09 | Checked electrically, not by eye: GPIOD ODR read over SWD every 250 ms alternates `0x4000`/`0x5000`, so green toggles every 500 ms and red is steady on. [evidence/h02_gpiod_odr_20261109.txt](evidence/h02_gpiod_odr_20261109.txt) |
| H-03 | A | `tools/swo_capture.sh 10` | Banner `motor-node fw 0.1.0-stage1 node=1`, reset cause listed, `clock: src=HSE sysclk=168000000 pclk1=42000000` | PASS | 2026-11-09 | Exact match; reset cause `PIN` (OpenOCD reset). [evidence/h03_boot_20261109.txt](evidence/h03_boot_20261109.txt) |
| H-04 | A | SWO log from H-03 | `can: 500000 bit/s presc=6 bs1=11 bs2=2 sjw=1 sp=85.7%` | PASS | 2026-11-09 | Exact match |
| H-05 | A | SWO log from H-03 | `can: selftest (silent loopback) PASS` | PASS | 2026-11-09 | At t=2 ms |
| H-06 | A | SWO log, no transceiver fitted | `can: normal mode, node 1, state READY ...`, then `bus-off ENTER -> FAULT`: TX bits read back recessive on the pulled-up RX, so bit errors occur. Bus-off/recovered lines at most 1 per second; the status line every 5 s shows `state=FAULT` and a rising `boff=` count | PASS (2nd run) | 2026-11-09 | **Run 1 FAIL:** behaviour was right (`state=FAULT err=0x0c`, boff 1341 after 5 s) but the `bus-off ENTER` line never appeared, because a shared log limiter let error-passive edges take every slot; those lines also showed `rec=255` from the bus-off recovery count. Fixed in `poll_bus_errors` with one limiter per event type and no passive logging while bus-off. **Run 2 PASS:** `bus-off ENTER -> FAULT (events=1)` at 103 ms, `lec=5` (bit dominant error), ~274 bus-off/s. [evidence/h03_boot_20261109.txt](evidence/h03_boot_20261109.txt) (run 1), [evidence/h06_busoff_20261109_r2.txt](evidence/h06_busoff_20261109_r2.txt) (run 2) |
| H-06b | B, no other node | SWO log with transceiver fitted but no other node on the bus | `error-passive ENTER` (ACK errors stop at error-passive, no bus-off), then `tx mailboxes full`. `state=READY`, `err=0x0a` | NOT RUN | | Needs transceiver |
| H-07 | B | Sniff the bus | `0x701` DLC 8 every 100 ms (±1 ms), `[0]=01`, `[1]=00`, sequence `[2..3]` +1 per frame, uptime `[4..7]` +100 | NOT RUN | | Needs transceiver + USB-CAN adapter |
| H-08 | B | Send `0x201 [01 00 78 56 34 12]` (PING) | `0x181 [01 00 78 56 34 12]`, orange LED toggles, SWO `cmd PING ... -> OK` | NOT RUN | | Needs transceiver + USB-CAN adapter |
| H-09 | B | Send `0x201 [02 00 DC 05 00 00]` (SET_SPEED 1500) | `0x181 [02 00 DC 05 00 00]`, blue LED on, heartbeat `[0]=02` | NOT RUN | | Needs transceiver + USB-CAN adapter |
| H-10 | B | Send `0x201 [02 00 58 1B 00 00]` (SET_SPEED 7000) | `0x181 [02 03 DC 05 00 00]` (OUT_OF_RANGE, setpoint still 1500) | NOT RUN | | Needs transceiver + USB-CAN adapter |
| H-11 | B | Send `0x201 [03 00 00 00 00 00]` (STOP) | `0x181 [03 00 00 00 00 00]`, blue LED off once the motor model reaches 0, heartbeat `[0]=01` | NOT RUN | | Needs transceiver + USB-CAN adapter |
| H-12 | B | Short CANH–CANL for ~1 s, then remove the short | SWO `bus-off ... -> FAULT`, red LED on. Heartbeats resume with `[0]=03`, `[1]` has bit `0x04`. SET_SPEED → status `04`; CLEAR_FAULT `0x201 [04 00 00 00 00 00]` → `[0]=01`, red off | NOT RUN | | Needs transceiver + USB-CAN adapter |

How to record a result: write PASS/FAIL, the date, and in Notes the evidence
(SWO `.txt` file name, sniffer log, or what differed from Expected).
