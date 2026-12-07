# libhdlc

HDLC framing in portable C11. Used by libxmsg, by the HDLCGW and XMSGGW firmware and by RC422Dev. It depends on nothing else here: build it alone with `-DLIBXMSG_WITH_XMSG=OFF`. Longer notes: [extras/docs/libhdlc](../../extras/docs/libhdlc/README.md).

| Folder | What is in it |
|---|---|
| [`esp32s2/`](esp32s2/README.md) | The synchronous line on an ESP32-S2. |

| File | What it does |
|---|---|
| [`libhdlc.h`](libhdlc.h) | Includes the whole API. |
| [`hdlc.h`](hdlc.h), [`hdlc.c`](hdlc.c) | Bit-level HDLC/SDLC: stuffing, flags, aborts, CRC-16, control field. |
| [`byte_frame.h`](byte_frame.h), [`byte_frame.c`](byte_frame.c) | RFC 1662 frames on a byte stream (USB serial, TCP). |
| [`control_frame.h`](control_frame.h), [`control_frame.c`](control_frame.c) | Messages between a host PC and gateway firmware. |
| [`ring_buffer.h`](ring_buffer.h), [`ring_buffer.c`](ring_buffer.c) | Byte ring shared between tasks or threads, with a lock. Not on the Pico (L-PICO in [BUGS.md](../../extras/BUGS.md)). |
| [`spsc_ring.h`](spsc_ring.h), [`spsc_ring.c`](spsc_ring.c) | Lock-free byte ring for one writer and one reader. |
| [`hot_path.h`](hot_path.h) | Places per-byte code and data in internal RAM. |

[Back to the repository README](../../README.md)
