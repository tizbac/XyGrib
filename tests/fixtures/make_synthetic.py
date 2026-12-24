#!/usr/bin/env python3
"""Generate the tiny deterministic GRIB2 fixture used by the screenshot tests.

The file has three regular lat/lon fields over Italy (5..25E, 35..50N):
  * 2 m temperature (GRB_TEMP) with a north-south gradient,
  * 10 m U and V wind (GRB_WIND_VX / GRB_WIND_VY) with a smooth pattern.
It is deliberately small and self-contained so the tests need no network or
external GRIB files.  Run: python3 make_synthetic.py synthetic.grib
"""
import math
import struct
import sys
from pathlib import Path


def section1():
    # Centre 80 (ItaliaMeteo), master table 2, reference 2026-12-18 12:00 UTC,
    # forecast time 0.  This is the header shape the reader already accepts.
    return bytes.fromhex("0000001501005000ff0f000107ea0c120c00000101")


def section3(ni, nj, lon1, lat1, lon2, lat2):
    # Earth shape 6 (spherical) with all radius fields missing, then grid
    # template 3.0 (regular latitude/longitude).
    earth = bytes.fromhex("06ff" "ffffffff" "ff" "ffffffff" "ff" "ffffffff")
    body = earth + struct.pack(">IIII", ni, nj, 0, 0xFFFFFFFF)
    body += struct.pack(
        ">iiBiiIIB",
        int(round(lat1 * 1e6)),
        int(round(lon1 * 1e6)),
        0x30,
        int(round(lat2 * 1e6)),
        int(round(lon2 * 1e6)),
        int(round((lon2 - lon1) / (ni - 1) * 1e6)),
        int(round((lat2 - lat1) / (nj - 1) * 1e6)),
        0x40,
    )
    return struct.pack(">IBBIBBH", 14 + len(body), 3, 0, ni * nj, 0, 0, 0) + body


def message(ni, nj, cat, num, surface_type, surface_value, values):
    assert len(values) == ni * nj
    ref = math.floor(min(values)) - 2.0
    bits = 12
    scale_bits = 4
    step = 1.0 / (1 << scale_bits)
    codes = [min(4095, max(0, int(round((v - ref) / step)))) for v in values]

    packed = bytearray()
    acc = nbits = 0
    for code in codes:
        acc = (acc << bits) | code
        nbits += bits
        while nbits >= 8:
            nbits -= 8
            packed.append((acc >> nbits) & 0xFF)
            acc &= (1 << nbits) - 1
    if nbits:
        packed.append((acc << (8 - nbits)) & 0xFF)

    sec1 = section1()
    sec3 = section3(ni, nj, 5.0, 35.0, 25.0, 50.0)
    sec4 = bytearray(
        bytes.fromhex(
            "00000022 04 0000 0000 0000 0002 003e 00 00000000"
            " 00 00 67 00 00000002 ffffffffffff".replace(" ", "")
        )
    )
    assert len(sec4) == 34
    sec4[9] = cat
    sec4[10] = num
    sec4[22] = surface_type
    sec4[24:28] = struct.pack(">I", surface_value)
    sec5 = (
        struct.pack(">I B I H", 21, 5, ni * nj, 0)
        + struct.pack(">f", ref)
        + struct.pack(">H", 0x8000 | scale_bits)
        + struct.pack(">H", 0)
        + struct.pack(">B", bits)
        + struct.pack(">B", 0)
    )
    assert len(sec5) == 21
    sec6 = bytes.fromhex("0000000606ff")
    sec7 = struct.pack(">IB", 5 + len(packed), 7) + bytes(packed)
    payload = sec1 + sec3 + sec4 + sec5 + sec6 + sec7 + b"7777"
    sec0 = struct.pack(">4sHBBQ", b"GRIB", 0xFFFF, 0, 2, 16 + len(payload))
    return sec0 + payload


def build(out):
    ni, nj = 41, 31
    lons = [5.0 + 0.5 * i for i in range(ni)]
    lats = [35.0 + 0.5 * j for j in range(nj)]
    temp, uwind, vwind = [], [], []
    for j in range(nj):
        for i in range(ni):
            x = (lons[i] - 5.0) / 20.0
            y = (lats[j] - 35.0) / 15.0
            temp.append(270.0 + 18.0 * y + 6.0 * math.sin(x * math.pi * 2.0))
            uwind.append(12.0 * math.sin(x * math.pi) + 4.0 * math.cos(y * math.pi))
            vwind.append(9.0 * math.cos(x * math.pi) - 3.0 * math.sin(y * math.pi))
    data = b"".join(
        [
            message(ni, nj, 0, 0, 103, 2, temp),   # 2 m temperature
            message(ni, nj, 2, 2, 103, 10, uwind),  # 10 m U wind
            message(ni, nj, 2, 3, 103, 10, vwind),  # 10 m V wind
        ]
    )
    Path(out).write_bytes(data)
    print("wrote", out, len(data), "bytes")


if __name__ == "__main__":
    build(sys.argv[1] if len(sys.argv) > 1 else "synthetic.grib")
