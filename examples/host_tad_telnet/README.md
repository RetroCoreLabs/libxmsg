# host_tad_telnet

Gives each telnet client its own terminal session on a SINTRAN machine, over an HDLC-over-TCP link. How to run it and its switches: [Quick start](../../README.md#quick-start). It has its own socket code and does not use `xmsg::tcp`.

| File | What it does |
|---|---|
| [`host_tad_telnet.c`](host_tad_telnet.c) | The program. |
| [`CMakeLists.txt`](CMakeLists.txt) | Its build; on Windows it is linked so that it needs no extra DLLs. |

[Back to the repository README](../../README.md)
