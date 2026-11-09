# Test record — Stage 1 (CAN)

Node under test: `NODE_ID=1`, `CAN_BITRATE=500000`, firmware `0.1.0-stage1`.
Frames are written as `ID [data bytes in hex]`.

## Unit tests (host)

Run with `pio test -e native` (U-xx) and `python3 tools/test_swo_decode.py` (S-xx).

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
| S-01 | ITM 1-byte packets on port 0 reassemble text, sync detected | PASS | 2026-11-09 |
| S-02 | 2/4-byte packets keep byte order; ports kept separate | PASS | 2026-11-09 |
| S-03 | Timestamp, overflow, extension and hardware packets skipped | PASS | 2026-11-09 |
| S-04 | Truncated trailing packet handled | PASS | 2026-11-09 |
| B-01 | `pio run` builds firmware without warnings in project code (10 988 B flash, 236 B RAM) | PASS | 2026-11-09 |

## Hardware tests (STM32F407G-DISC1)

Setup A needs only the board on USB. Setup B adds a 3.3 V transceiver on
PD0/PD1, a 120 Ω terminated bus, and a USB-CAN adapter on the host at 500 kbit/s.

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
| H-11 | B | Send `0x201 [03 00 00 00 00 00]` (STOP) | `0x181 [03 00 00 00 00 00]`, blue LED off, heartbeat `[0]=01` | NOT RUN | | Needs transceiver + USB-CAN adapter |
| H-12 | B | Short CANH–CANL for ~1 s, then remove the short | SWO `bus-off ENTER -> FAULT`, red LED on. Heartbeats resume with `[0]=03`, `[1]` has bit `0x04`. SET_SPEED → status `04`; CLEAR_FAULT `0x201 [04 00 00 00 00 00]` → `[0]=01`, red off | NOT RUN | | Needs transceiver + USB-CAN adapter |

How to record a result: write PASS/FAIL, the date, and in Notes the evidence
(SWO `.txt` file name, sniffer log, or what differed from Expected).
