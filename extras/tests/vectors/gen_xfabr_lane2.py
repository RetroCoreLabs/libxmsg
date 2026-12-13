# gen_xfabr_lane2.py - makes xfabr_lane2.h from nd-lang docs/measurements/xfabr-lane2-2026-12-13.md.
# Usage: python3 gen_xfabr_lane2.py <that .md> xfabr_lane2.h
import re, sys
doc = open(sys.argv[1]).read().split("## Every word read")[1].split("## Which program")[0]
blocks = []
cur = None
for line in doc.splitlines():
    m = re.match(r"== line \d+ bank (\d+) X (\d+)", line)
    if m:
        cur = [int(m.group(1)), int(m.group(2), 8), []]
        blocks.append(cur)
        continue
    m = re.match(r"(\d{6}): (.*)", line)
    if m and cur:
        cur[2] += [int(x, 8) for x in m.group(2).split()]
seen = set()
out = ["/* Generated from nd-lang docs/measurements/xfabr-lane2-2026-12-13.md, \"Every word read\" (lane 2,",
       " * run 1): each XFABR block as XMSG-COMMAND M read it. Made by gen_xfabr_lane2.py; never edit by hand. */",
       "#ifndef XFABR_LANE2_VECTORS_H", "#define XFABR_LANE2_VECTORS_H", "#include <stdint.h>", ""]
names = []
for bank, addr, words in blocks:
    key = (bank, addr)
    if key in seen:
        continue
    seen.add(key)
    n = "lane2_b%o_%06o" % (bank, addr)
    names.append((n, bank, addr, len(words)))
    out.append("static const uint16_t %s[%d] = {" % (n, len(words)))
    for i in range(0, len(words), 8):
        out.append("    " + ", ".join("0%06o" % w for w in words[i:i + 8]) + ",")
    out.append("};")
out.append("")
out.append("#endif")
open(sys.argv[2], "w").write("\n".join(out) + "\n")
print(names)
