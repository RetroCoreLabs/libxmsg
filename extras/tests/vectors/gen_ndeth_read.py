#!/usr/bin/env python3
"""gen_ndeth_read.py - make ndeth_read_d100_d102.h from RetroIO's capture-read.txt.

Usage: gen_ndeth_read.py CAPTURE-READ-TXT > ndeth_read_d100_d102.h

CAPTURE-READ-TXT is RetroIO DOC/captures/FA-READ-WRITE-2026-08-04/capture-read.txt (in the RetroIO
repository under src/). Each capture line is "time length hex". Every ND frame (802.3 length, LLC
A8 A8 03) between 02:29:10.703 and 02:29:16.778 is written out - the same records as
fa_read_d100_d102.h, a D100 client reading PATCH-FILE:OUT from the D102 file server - cut at the
declared 802.3 length, so the Ethernet padding (which is not message, and in this capture is not
always zero) is left out. Nothing is changed or reordered.
"""
import sys

FIRST = "02:29:10.703"
LAST = "02:29:16.778"


def main():
    # LF on every system: the repository is LF only (on Windows print would write CR LF).
    sys.stdout.reconfigure(newline="\n")
    rows = []
    with open(sys.argv[1], encoding="ascii") as f:
        for line in f:
            parts = line.split()
            if len(parts) < 3:
                continue
            t, hexs = parts[0], parts[2]
            if t < FIRST or t > LAST:
                continue
            b = bytes.fromhex(hexs)
            if len(b) < 28 or b[14:17] != b"\xa8\xa8\x03":
                continue
            declared = (b[12] << 8) | b[13]
            rows.append((t, b[: 14 + declared].hex().upper()))
    out = sys.stdout
    out.write("/*\n")
    out.write(" * ndeth_read_d100_d102.h - every ND Ethernet frame of one COSMOS file read, in order.\n")
    out.write(" *\n * SPDX-License-Identifier: MIT\n * Copyright (c) 2026 Ronny Hansen\n *\n")
    out.write(" * Made by gen_ndeth_read.py from RetroIO DOC/captures/FA-READ-WRITE-2026-08-04/\n")
    out.write(" * capture-read.txt, records %s to %s (the read of fa_read_d100_d102.h).\n" % (FIRST, LAST))
    out.write(" * Each entry is one whole frame from the destination MAC to the declared 802.3 length\n")
    out.write(" * (padding left out). D100 is 08:00:26:64:00:00, D102 08:00:26:66:00:00.\n */\n")
    out.write("#ifndef NDETH_READ_D100_D102_H\n#define NDETH_READ_D100_D102_H\n\n")
    out.write("typedef struct NdEthVectorFrame\n{\n    const char *time; /**< capture time */\n")
    out.write("    const char *hex;  /**< the frame */\n} NdEthVectorFrame;\n\n")
    out.write("static const NdEthVectorFrame k_ndeth_read_frames[] = {\n")
    for t, h in rows:
        out.write('    {"%s",\n' % t)
        chunks = [h[i : i + 88] for i in range(0, len(h), 88)]
        for i, c in enumerate(chunks):
            end = "},\n" if i == len(chunks) - 1 else "\n"
            out.write('     "%s"%s' % (c, end))
    out.write("};\n\n#endif /* NDETH_READ_D100_D102_H */\n")


if __name__ == "__main__":
    main()
