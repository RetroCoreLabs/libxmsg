# libhdlc tests

Unit tests of the code in `src/libhdlc`, run with the others by `ctest`.

| Test | What it checks |
|---|---|
| [`test_hdlc.c`](test_hdlc.c) | CRC, bit stuffing, decoder, control field. |
| [`test_fcs.c`](test_fcs.c) | The frame check against a captured value. |
| [`test_byte_frame.c`](test_byte_frame.c), [`test_byte_frame_engine.c`](test_byte_frame_engine.c) | Byte framing, short form and engine. |
| [`test_control_frame.c`](test_control_frame.c) | Control frames. |
| [`test_ring_buffer.c`](test_ring_buffer.c), [`test_spsc_ring.c`](test_spsc_ring.c) | The two ring buffers. |
| [`test_util.h`](test_util.h) | The test helpers. |
| [`CMakeLists.txt`](CMakeLists.txt) | Registers the tests. |

[Back to the repository README](../../../README.md)
