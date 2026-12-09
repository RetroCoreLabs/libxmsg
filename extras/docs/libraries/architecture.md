# The four libraries and how they fit together

This repository holds four C libraries. Together they let a small program, on a PC or on a
microcontroller board, talk to a Norsk Data machine running SINTRAN III over the same link the
machines use between themselves. The ND machines call that link XMSG.

![The four libraries, the tools that use them and the path to a SINTRAN machine](../../assets/architecture-map.svg)

## Why there are four

Each library does one job and knows nothing about the ones above it.

| Library | The one job | Why it is separate |
|---|---|---|
| [libhdlc](libhdlc.md) | Put a frame on a wire, and take one off | A board that only forwards frames (HDLCGW, RC422Dev) needs this and nothing else |
| [libxmsg](libxmsg.md) | Be an XMSG node: hold the link, number and acknowledge messages, keep names, run terminal sessions | A program that talks to SINTRAN needs this, whatever carries the bytes |
| [libxmsg_tcp](libxmsg_tcp.md) | Carry those bytes over a TCP socket | Only PC programs have sockets. A board brings its own transport, so this stays optional |
| [libcosmos](libcosmos.md) | Read, write and list files (client) or offer files (server) | Only file tools need it, and it must not drag a file system into a terminal program |

Each library uses the one below it in the picture: libcosmos uses libxmsg, libxmsg uses libhdlc.
libxmsg_tcp sits beside libhdlc and only moves bytes for libxmsg.

## What every library leaves to your program

libxmsg starts no threads, opens no sockets and opens no files. Your program gives it what it
cannot know:

- **the transport**: a function that writes bytes (it must not block);
- **the clock**: the time in milliseconds, passed in on every call;
- **a place to keep the message counts**: SINTRAN drops a message whose number it does not expect,
  so the count has to survive a restart (a file on a PC, flash on a board);
- **a log sink**, if you want log lines.

That is why the same code runs on an ESP32 board, on a Raspberry Pi Pico and on a PC. libcosmos
follows the same rule: the server does not open files, you hand it storage functions. The
libxmsg page lists the parts of that interface; the header is `xmsg_ports.h`.

## Two paths to a machine

```mermaid
flowchart LR
    T["Your tool"] --> X["libxmsg node"]
    X -->|"bytes"| H["libhdlc: frames"]
    H --> L["Synchronous HDLC line<br/>on a board"]
    X -->|"bytes"| P["libxmsg_tcp"]
    P --> S["TCP stream<br/>nd100x --hdlc or a gateway"]
    L --> N["SINTRAN machine"]
    S --> N
```

- **A board** (ESP32-S2 or Pico) puts the frames on a real synchronous line itself. libhdlc does
  the framing there.
- **A PC program** reaches the machine through a TCP stream that carries the same frames: the
  emulator nd100x offers one with `--hdlc`, and a gateway board can offer one too. libxmsg_tcp
  does the socket work.

## Who uses them

| Program | Repository | Uses |
|---|---|---|
| HDLCGW, an ESP32-S2 line gateway | HDLCGW | libhdlc |
| XMSGGW, an ESP32-S2 XMSG node with telnet and FTP | HDLCGW | libhdlc, libxmsg, libcosmos |
| RC422Dev, a Raspberry Pi Pico line adapter | RC422Dev | libhdlc |
| ndmonlib's network side | ndmonlib | libhdlc, libxmsg |
| host_tad_telnet | [here](../../../examples/host_tad_telnet/README.md) | libhdlc, libxmsg |

This table is from the repository [README](../../../README.md#who-uses-them). The README also says how
libxmsg relates to ndmonlib: ndmonlib plays the operating system inside an emulated machine, and
libxmsg plays the wire between two machines.

## What is not finished

The state of each library, and the defects by number, are in the [README](../../../README.md#status)
and in [Known defects](../../BUGS.md). The page of each library says what its own gaps are.
