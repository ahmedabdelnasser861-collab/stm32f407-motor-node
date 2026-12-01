#!/usr/bin/env bash
# Run the Stage 1.5 (FreeRTOS) on-board tests and keep the evidence.
#
#   1. flash the normal build, capture 11 s       -> R-01..R-07
#   2. inject fault 1 (task hang) at 3 s          -> R-08
#   3. inject fault 2 (configASSERT) at 3 s       -> R-09
#   4. flash the looptest build, capture 12 s     -> L-01..L-14
#   5. flash the normal build again (board left in production firmware)
#
# Usage: tools/rtos_hw_tests.sh [outdir]   (default swo/rtos_<date>)
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(dirname "$HERE")"
cd "$ROOT"

PIO="${PIO:-$(command -v pio || echo "$HOME/.platformio/penv/bin/pio")}"
NM="$HOME/.platformio/packages/toolchain-gccarmnoneeabi/bin/arm-none-eabi-nm"
OUT="${1:-swo/rtos_$(date +%Y%m%d)}"
mkdir -p "$OUT"

step() { echo; echo "=== $* ===" >&2; }

step "flash normal build"
"$PIO" run -e disco_f407vg -t upload > "$OUT/upload_normal.log" 2>&1
grep -q "Verified OK" "$OUT/upload_normal.log"
ADDR=$("$NM" .pio/build/disco_f407vg/firmware.elf | awk '$3=="g_debug_fault"{print "0x"$1}')
echo "g_debug_fault @ $ADDR" >&2

step "R: boot + 11 s run"
"$HERE/swo_capture.sh" 11 "$OUT/r_boot.bin" > /dev/null

step "R-08: fault 1 (task hang)"
INJECT_AT_MS=3000 INJECT_CMD="mww $ADDR 1" "$HERE/swo_capture.sh" 6 "$OUT/r_wdg_hang.bin" > /dev/null

step "R-09: fault 2 (configASSERT)"
INJECT_AT_MS=3000 INJECT_CMD="mww $ADDR 2" "$HERE/swo_capture.sh" 6 "$OUT/r_wdg_assert.bin" > /dev/null

step "L: looptest build"
"$PIO" run -e disco_f407vg_looptest -t upload > "$OUT/upload_looptest.log" 2>&1
grep -q "Verified OK" "$OUT/upload_looptest.log"
"$HERE/swo_capture.sh" 12 "$OUT/l_looptest.bin" > /dev/null

step "restore normal build"
"$PIO" run -e disco_f407vg -t upload > "$OUT/upload_restore.log" 2>&1
grep -q "Verified OK" "$OUT/upload_restore.log"

echo >&2
echo "done; decoded logs:" >&2
ls -1 "$OUT"/*.txt >&2
grep -h "looptest: done" "$OUT/l_looptest.txt" >&2 || true
