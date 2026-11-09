#!/usr/bin/env python3
"""Unit tests for swo_decode.py:  python3 tools/test_swo_decode.py"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from swo_decode import decode  # noqa: E402

SYNC = bytes([0, 0, 0, 0, 0, 0x80])


def sw(port, payload):
    size_bits = {1: 1, 2: 2, 4: 3}[len(payload)]
    return bytes([(port << 3) | size_bits]) + payload


class DecodeTest(unittest.TestCase):
    # S-01 one-byte packets on port 0 reassemble the text
    def test_s01_text(self):
        data = SYNC + b"".join(sw(0, bytes([c])) for c in b"hi\n")
        ports, stats = decode(data)
        self.assertEqual(bytes(ports[0]), b"hi\n")
        self.assertEqual(stats["sync"], 1)
        self.assertEqual(stats["sw_source"], 3)

    # S-02 2/4-byte packets are little-endian byte order; ports kept apart
    def test_s02_sizes_and_ports(self):
        data = sw(0, b"ab") + sw(1, b"X") + sw(0, b"cdef")
        ports, _ = decode(data)
        self.assertEqual(bytes(ports[0]), b"abcdef")
        self.assertEqual(bytes(ports[1]), b"X")

    # S-03 timestamps, overflow, extension and hardware packets are skipped
    def test_s03_skip_protocol_packets(self):
        data = (sw(0, b"A")
                + bytes([0xC0, 0x81, 0x82, 0x03])   # local TS format 1 + continuation
                + bytes([0x30])                     # local TS format 2
                + bytes([0x70])                     # overflow
                + bytes([0x94, 0x80, 0x01])         # global TS 1
                + bytes([0x08])                     # extension, no continuation
                + bytes([0x0F, 0x01, 0x02, 0x03, 0x04])  # hw source (DWT), 4 bytes
                + sw(0, b"B"))
        ports, stats = decode(data)
        self.assertEqual(bytes(ports[0]), b"AB")
        self.assertEqual(stats["overflow"], 1)
        self.assertEqual(stats["local_ts"], 2)
        self.assertEqual(stats["global_ts"], 1)
        self.assertEqual(stats["extension"], 1)
        self.assertEqual(stats["hw_source"], 1)
        self.assertEqual(stats["unknown"], 0)

    # S-04 a truncated trailing packet does not crash or emit garbage
    def test_s04_truncated(self):
        ports, stats = decode(sw(0, b"A") + bytes([0x03, 0x41]))
        self.assertEqual(bytes(ports[0]), b"A")
        self.assertEqual(stats["truncated"], 1)


if __name__ == "__main__":
    unittest.main(verbosity=2)
