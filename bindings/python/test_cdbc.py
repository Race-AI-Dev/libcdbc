#!/usr/bin/env python3
# libcdbc — Compiled DBC for CAN signal decoding.
# Copyright (c) 2026 Race-AI. MIT License. See LICENSE file.

"""Smoke tests for libcdbc Python bindings."""

import sys
import os

# Add bindings dir to path
sys.path.insert(0, os.path.dirname(__file__))
import cdbc

def test_sha256():
    h = cdbc.sha256(b"abc")
    assert h[0] == 0xba and h[1] == 0x78 and h[31] == 0xad
    print("  sha256 OK")

def test_init(data_dir):
    cdbc.init(f"{data_dir}/signals.json")
    print("  init OK")

def test_lookups(data_dir):
    assert cdbc.signal_name(1) == "RPM"
    assert cdbc.signal_name(999) is None

    mapping = cdbc.Mapping(path=f"{data_dir}/mappings/bench.map")
    assert mapping.resolve("ShaftSpeed") == 1
    assert mapping.resolve("Unknown") == cdbc.SIG_NONE
    print("  lookups OK")

def test_schema_and_decode(fixture_dir):
    schema = cdbc.Schema(f"{fixture_dir}/bench.cdbc")
    decoder = cdbc.Decoder(schema)
    frame = bytes([0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70])
    signals = decoder.decode(0x000, frame)
    assert signals == []
    readings = decoder.decode(0x321, bytes.fromhex("E0 2E 58 1B 7B 00 01 00"))
    assert [(s.raw_bits, s.physical_value) for s in readings if s.signal_id == 1] == [(12000, 3000)]
    obd = cdbc.Decoder(cdbc.Schema(f"{fixture_dir}/obd2.cdbc"))
    response = obd.decode(0x7E8, bytes.fromhex("04 41 0C 2E E0 00 00 00"))
    assert [(s.signal_id, s.physical_value) for s in response if s.signal_id != 65535] == [(1, 3000)]
    print("  schema + decode OK")

if __name__ == "__main__":
    data_dir = sys.argv[1] if len(sys.argv) > 1 else "data"
    fixture_dir = sys.argv[2] if len(sys.argv) > 2 else f"{data_dir}/cdbc"

    print("Python binding tests:")
    test_sha256()
    test_init(data_dir)
    test_lookups(data_dir)
    test_schema_and_decode(fixture_dir)
    print(f"\nAll Python tests passed.")
