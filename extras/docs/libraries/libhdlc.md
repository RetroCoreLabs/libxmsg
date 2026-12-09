# libhdlc: frames on a line or a byte stream

![What libhdlc does with a frame](../../assets/libhdlc-map.svg)

## Why it is here

An ND machine talks over a synchronous HDLC line: a clock wire, a data wire, bits flowing all the
time. A PC has no such port, and a microcontroller has to build one out of an SPI block or a PIO
program. Every program in this family needs the same small job done first: **turn a frame into
what goes on the wire, and turn what comes off the wire back into frames**. libhdlc is that job
and nothing else. It depends on no other library here, so a board that only forwards frames
(HDLCGW, RC422Dev) takes libhdlc alone.

## What it does

| Part | Header | What it does |
|---|---|---|
| Bit-level HDLC | `libhdlc/hdlc.h` | Bit stuffing, the 0x7E flags, aborts and the CRC-16/X.25 frame check. The encoder gives packed line bytes (for SPI) or groups of 8 to 10 bits (for a Pico PIO). The decoder takes line bytes and reports each frame as good, CRC error, odd bit count or too long, with counters. |
| Byte-stream framing | `libhdlc/byte_frame.h` | RFC 1662 frames on a byte stream: USB serial, TCP, the nd100x bridge. libxmsg uses the full engine; HDLCGW and RC422Dev use a short form. |
| Control frames | `libhdlc/control_frame.h` | Messages between a host PC and gateway firmware on the same channel as line frames: commands, replies, log lines, statistics. See [control frames](../libhdlc/control-frames.md). |
| Rings | `libhdlc/ring_buffer.h`, `libhdlc/spsc_ring.h` | Byte queues between tasks, threads or an interrupt handler. `spsc_ring` has one writer and one reader and no lock; `ring_buffer` takes any number of writers with a lock. |
| Hot path | `libhdlc/hot_path.h` | Puts per-byte code and data in internal RAM on a board. |
| ESP32-S2 line | `libhdlc/esp32s2/` | The synchronous line on an ESP32-S2 (see [its README](../../../src/libhdlc/esp32s2/README.md)). |

## How it works

**On a synchronous line** a frame starts and ends with the flag `01111110`. The sender puts a 0
after every five 1 bits, so the flag can never appear inside a frame, and seven 1 bits in a row
abort it. The last two bytes are the CRC-16. The encoder does this one byte at a time; the
decoder undoes it and, when a whole byte holds no stuffing, flag or abort, takes it in one step.

**On a byte stream** the flag is the byte `0x7E`. A `0x7E` or `0x7D` inside the frame is sent as
`0x7D` followed by the byte XOR `0x20`. The two ends differ in *which* bytes they escape: nd100x
and the real ND machines escape only `0x7E` and `0x7D`; the USB gateways also escape every byte
below `0x20`. The decoder accepts both, and the encoder takes the set as a 32-bit mask. The
decoder's rules, from `byte_frame.h`:

- bytes before the first flag are thrown away;
- a flag with nothing collected is idle fill, so a run of flags is not a frame;
- `0x7D` followed by `0x7E` is an abort: the frame is dropped and is not counted as an FCS error;
- with the FCS check on, a run shorter than 4 bytes is a runt, and a good frame is handed over
  without its FCS bytes, which is what LAPB wants.

**A control frame** is a byte-stuffed frame that the gateway firmware keeps for itself. It is told
from a data frame by two things: the address byte is `0xFE`, and the check bytes are the CRC
register stored *without* the usual inversion. A good data frame leaves `0xF0B8` in the register,
a control frame leaves `0x0000`, so no frame can be taken for the other.

## Using it from a client or server tool

libhdlc is not called by a tool that talks to SINTRAN: libxmsg calls it. You use it directly when
you write a **gateway** (frames between a line and a USB or TCP stream) or a **line driver**:

```cmake
set(LIBXMSG_WITH_XMSG OFF CACHE BOOL "libhdlc only" FORCE)
add_subdirectory(path/to/libxmsg/src libxmsg)
target_link_libraries(app PRIVATE hdlc::hdlc)
```

On Arduino, put libxmsg in the sketchbook's `libraries` folder and `#include <libhdlc.h>` once.
More: the [libhdlc notes](../libhdlc/README.md).

## How it is tested

Plain C, one program per module, under `extras/tests/libhdlc`. The fixed vectors were computed
separately in Python, never by the library. A second, deliberately simple bit-by-bit receiver,
written straight from the HDLC rules, must report exactly the same bytes and frame ends as the
library on 2000 random lines full of flags, stuffing and aborts; that shows the whole-byte fast
path changes nothing.

## What is not finished

- **L-PICO:** `ring_buffer` has no lock on the Raspberry Pi Pico. A Pico build that includes it
  stops with an error; the Pico uses `spsc_ring`. See [Known defects](../../BUGS.md).
- Every file compiles for the Pico's Cortex-M0+, but nothing has run on a Pico yet.
