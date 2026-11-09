#!/usr/bin/env python3
"""Decode a raw SWO capture (ARMv7-M ITM packet stream, TPIU formatter off).

Usage:
    swo_decode.py FILE           print text from stimulus port 0
    swo_decode.py -p 1 FILE      another stimulus port
    swo_decode.py --all FILE     every software port, prefixed "[pN] "
    swo_decode.py --stats FILE   packet statistics on stderr
    FILE may be "-" for stdin.

Handles synchronisation, overflow, local/global timestamp and extension
packets (skipped), and software/hardware source packets of 1, 2 or 4 bytes.
"""
import argparse
import sys
from collections import Counter, defaultdict

_SIZES = {1: 1, 2: 2, 3: 4}


def decode(data):
    """Return (ports, stats).

    ports: dict port -> bytearray of software (ITM stimulus) payload bytes
    stats: Counter of packet kinds
    """
    ports = defaultdict(bytearray)
    stats = Counter()
    i, n = 0, len(data)

    def skip_continuation(j):
        # bytes with bit 7 set continue; the first byte without it ends the packet
        while j < n:
            c = data[j]
            j += 1
            if not c & 0x80:
                break
        return j

    while i < n:
        b = data[i]
        i += 1
        if b == 0x00:
            stats["sync_zero"] += 1
            continue
        if b == 0x80 and stats["sync_zero"] and i >= 2 and data[i - 2] == 0x00:
            stats["sync"] += 1
            continue
        if b == 0x70:
            stats["overflow"] += 1
            continue

        size_bits = b & 0x03
        if size_bits:
            size = _SIZES[size_bits]
            payload = data[i:i + size]
            i += size
            if len(payload) < size:
                stats["truncated"] += 1
                break
            if b & 0x04:
                stats["hw_source"] += 1
            else:
                stats["sw_source"] += 1
                ports[b >> 3].extend(payload)
            continue

        if (b & 0x0F) == 0x00:          # local timestamp (0x70 handled above)
            stats["local_ts"] += 1
            if b & 0x80:                # format 1, continuation bytes follow
                i = skip_continuation(i)
            continue
        if b in (0x94, 0xB4):           # global timestamp 1 / 2
            stats["global_ts"] += 1
            i = skip_continuation(i)
            continue
        if (b & 0x0B) == 0x08:          # extension
            stats["extension"] += 1
            if b & 0x80:
                i = skip_continuation(i)
            continue

        stats["unknown"] += 1
    return ports, stats


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("file", help='raw SWO capture, or "-" for stdin')
    ap.add_argument("-p", "--port", type=int, default=0, help="stimulus port (default 0)")
    ap.add_argument("--all", action="store_true", help="print every software port")
    ap.add_argument("--stats", action="store_true", help="packet statistics on stderr")
    args = ap.parse_args(argv)

    if args.file == "-":
        data = sys.stdin.buffer.read()
    else:
        with open(args.file, "rb") as fh:
            data = fh.read()

    ports, stats = decode(data)

    if args.all:
        for port in sorted(ports):
            for line in ports[port].decode("utf-8", "replace").splitlines():
                print("[p%d] %s" % (port, line))
    else:
        sys.stdout.write(ports.get(args.port, bytearray()).decode("utf-8", "replace"))
        sys.stdout.flush()

    if args.stats:
        summary = ", ".join("%s=%d" % kv for kv in sorted(stats.items())) or "empty"
        print("swo_decode: %d bytes: %s" % (len(data), summary), file=sys.stderr)
    if not stats["sw_source"]:
        print("swo_decode: no ITM software packets found (wrong SWO baud or traceclk?)",
              file=sys.stderr)
        return 1
    if stats["unknown"] > max(10, stats["sw_source"] // 10):
        print("swo_decode: many unknown headers (%d) - stream probably at wrong baud"
              % stats["unknown"], file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
