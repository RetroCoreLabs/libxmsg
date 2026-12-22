# libxmsg

SINTRAN III XMSG over LAPB over HDLC. No threads, no sockets, no file system: the program supplies the transport, time, storage and logging through [`xmsg_ports.h`](xmsg_ports.h). Depends on [libhdlc](../libhdlc/README.md).

| Folder | What is in it |
|---|---|
| [`lapb/`](lapb/README.md) | The link between two machines. |
| [`sintran/`](sintran/README.md) | The header in front of every datagram. |
| [`xmsg/`](xmsg/README.md) | Datagrams, the node and its sessions. |
| [`xrout/`](xrout/README.md) | Names and routes (the XROUT service). |
| [`tad/`](tad/README.md) | Terminal sessions, both directions. |
| [`term/`](term/README.md) | Telnet and command-line handling. |
| [`auth/`](auth/README.md) | Users, passwords and the login dialogue. |
| [`cli/`](cli/README.md) | The command engine: tables of commands, help, shortened words, rights. |
| [`console/`](console/README.md) | The login and command line of a gateway. |
| [`kernel/`](kernel/README.md) | The XMSG kernel's tables in SINTRAN's layout (basefield, systems, ports, tasks). |
| [`log/`](log/README.md) | The one diagnostics channel. |
| [`gen/`](gen/README.md) | Generated wire-format headers. |

| File | What it does |
|---|---|
| [`xmsg.h`](xmsg.h) | Includes the whole API. |
| [`xmsg_config.h`](xmsg_config.h) | Compile-time sizes and switches; they decide the RAM use. |
| [`xmsg_ports.h`](xmsg_ports.h) | The services an application supplies. |
| [`xmsg_errors.h`](xmsg_errors.h) | The return codes used by libxmsg and libcosmos. |
| [`xmsg_endian.h`](xmsg_endian.h) | Big-endian words in byte buffers. |
| [`xmsg_time.h`](xmsg_time.h) | How long since a moment on the program's millisecond clock, right across the 49-day wrap. |

[Back to the repository README](../../README.md)
