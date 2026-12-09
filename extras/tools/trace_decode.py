#!/usr/bin/env python3
"""Read a raw line trace written by the integration tests (ND100X_TRACE_FILE).

SPDX-License-Identifier: MIT
Copyright (c) 2026 Ronny Hansen

The trace has one line per chunk, "TX <ms> <hex>" or "RX <ms> <hex>", of the raw HDLC byte stream (flags and
byte stuffing included). This cuts it into frames and prints them in the order they happened.

    python extras/tools/trace_decode.py frames TRACE [LAST_N]   every frame, or the last N
    python extras/tools/trace_decode.py acks TRACE              the short-ack counter bytes, per direction

A frame is: address, control, information, 2 bytes of check sequence (not checked here). The
information of a data frame is the 14-byte SINTRAN header, the 14-byte XMSG sub-header and then the
body ("acks" reads body bytes 0-1 = 07A2 and byte 4, the counter).
"""
import sys


def read_chunks(path):
    with open(path, encoding="ascii") as f:
        for line in f:
            parts = line.split()
            if len(parts) == 3:  # direction, milliseconds since the first byte, hex
                yield parts[0], bytes.fromhex(parts[2]), int(parts[1])
            elif len(parts) == 2:  # older traces had no time
                yield parts[0], bytes.fromhex(parts[1]), None


def all_frames(path):
    buf = {"TX": b"", "RX": b""}
    out = []
    for direction, chunk, ms in read_chunks(path):
        buf[direction] += chunk
        parts = buf[direction].split(b"\x7e")
        buf[direction] = parts[-1]
        for part in parts[:-1]:
            if not part:
                continue
            frame = bytearray()
            escaped = False
            for x in part:
                if escaped:
                    frame.append(x ^ 0x20)
                    escaped = False
                elif x == 0x7D:
                    escaped = True
                else:
                    frame.append(x)
            out.append((direction, bytes(frame), ms))
    return out


def describe(direction, frame, ms=None):
    if ms is not None:
        return "%7d ms  %s" % (ms, describe(direction, frame))
    if len(frame) < 4:
        return "%s short %s" % (direction, frame.hex())
    address, control = frame[0], frame[1]
    info = frame[2:-2]
    if control & 1 == 0:
        return "%s I ns=%d nr=%d addr=%02X len=%d %s" % (
            direction, (control >> 1) & 7, (control >> 5) & 7, address, len(info), info.hex())
    kinds = {0x01: "RR", 0x05: "RNR", 0x09: "REJ", 0x3F: "SABM", 0x73: "UA", 0x53: "DISC", 0x1F: "DM"}
    kind = kinds.get(control & 0xEF, "S/U %02X" % control)
    return "%s %s nr=%d addr=%02X %s" % (direction, kind, (control >> 5) & 7, address, info.hex())


def main(argv):
    if len(argv) < 3 or argv[1] not in ("frames", "acks"):
        print(__doc__)
        return 2
    frames = all_frames(argv[2])
    if argv[1] == "frames":
        last = int(argv[3]) if len(argv) > 3 else len(frames)
        for direction, frame, ms in frames[-last:]:
            print(describe(direction, frame, ms))
        print("frames", len(frames))
        return 0
    counters = {"TX": [], "RX": []}
    for direction, frame, _ms in frames:
        if len(frame) < 4 or frame[1] & 1:
            continue
        body = frame[2:-2][28:]
        if len(body) >= 8 and body[0] == 0x07 and body[1] == 0xA2:
            counters[direction].append(body[4])
    for direction in ("RX", "TX"):
        print(direction, "short acks", len(counters[direction]))
        print(" ".join("%02X" % x for x in counters[direction]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
