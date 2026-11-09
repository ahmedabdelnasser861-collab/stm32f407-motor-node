#!/usr/bin/env bash
# Capture SWO (ITM) output from the STM32F407G-DISC1 through its on-board
# ST-LINK using OpenOCD, then decode stimulus port 0 to text.
#
# Usage:  tools/swo_capture.sh [seconds] [outfile.bin]
#   seconds   capture length, default 10
#   outfile   raw SWO stream, default swo/swo_<timestamp>.bin
#             (decoded text is written next to it as .txt)
#
# Environment:
#   OPENOCD=/path/to/openocd   override OpenOCD binary
#   NO_RESET=1                 attach without resetting (no boot banner)
#
# TRACECLK and SWO_BAUD must match the firmware (board.h: HCLK 168 MHz,
# SWO_BAUD 2 MHz). The firmware configures TPIU/ITM itself; OpenOCD only
# needs to start the ST-LINK trace capture with the same settings.
set -euo pipefail

DURATION="${1:-10}"
OUT="${2:-swo/swo_$(date +%Y%m%d_%H%M%S).bin}"
TRACECLK=168000000
SWO_BAUD=2000000

if ! [[ "$DURATION" =~ ^[0-9]+$ ]] || [ "$DURATION" -lt 1 ]; then
    echo "error: seconds must be a positive integer, got '$DURATION'" >&2
    exit 2
fi
case "$OUT" in
    *[[:space:]]*) echo "error: output path must not contain spaces" >&2; exit 2 ;;
esac

PIO_OCD="$HOME/.platformio/packages/tool-openocd"
if [ -n "${OPENOCD:-}" ]; then
    :
elif [ -x "$PIO_OCD/bin/openocd" ]; then
    OPENOCD="$PIO_OCD/bin/openocd"
elif command -v openocd >/dev/null 2>&1; then
    OPENOCD="$(command -v openocd)"
else
    echo "error: openocd not found. Install with:" >&2
    echo "  ~/.platformio/penv/bin/pio pkg install -g -t platformio/tool-openocd" >&2
    exit 1
fi

SCRIPTS_ARGS=()
if [ -d "$PIO_OCD/openocd/scripts" ] && [[ "$OPENOCD" == "$PIO_OCD"* ]]; then
    SCRIPTS_ARGS=(-s "$PIO_OCD/openocd/scripts")
fi

RESET_CMD="reset run"
[ "${NO_RESET:-0}" = "1" ] && RESET_CMD="echo {attached without reset}"

mkdir -p "$(dirname "$OUT")"
rm -f "$OUT"
TXT="${OUT%.bin}.txt"

echo "swo_capture: ${DURATION}s, traceclk=${TRACECLK} swo=${SWO_BAUD} -> $OUT" >&2

"$OPENOCD" "${SCRIPTS_ARGS[@]}" -f board/stm32f4discovery.cfg \
    -c "stm32f4x.tpiu configure -protocol uart -formatter 0 -traceclk $TRACECLK -pin-freq $SWO_BAUD -output {$OUT}" \
    -c "init" \
    -c "stm32f4x.tpiu enable" \
    -c "itm port 0 on" \
    -c "$RESET_CMD" \
    -c "sleep $((DURATION * 1000))" \
    -c "stm32f4x.tpiu disable" \
    -c "shutdown"

if [ ! -s "$OUT" ]; then
    echo "swo_capture: no SWO bytes captured. Check: board connected, SB12 closed," >&2
    echo "             firmware running at 168 MHz, SWO_BAUD matches board.h." >&2
    exit 1
fi

HERE="$(cd "$(dirname "$0")" && pwd)"
python3 "$HERE/swo_decode.py" --stats "$OUT" | tee "$TXT"
echo "swo_capture: raw $(wc -c < "$OUT" | tr -d ' ') bytes in $OUT, text in $TXT" >&2
