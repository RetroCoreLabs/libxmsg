# libxmsg

[![build](https://github.com/RetroCoreLabs/libxmsg/actions/workflows/build.yml/badge.svg)](https://github.com/RetroCoreLabs/libxmsg/actions/workflows/build.yml)
[![release](https://img.shields.io/github/v/release/RetroCoreLabs/libxmsg)](https://github.com/RetroCoreLabs/libxmsg/releases)
[![licence](https://img.shields.io/github/license/RetroCoreLabs/libxmsg)](LICENSE)
[![downloads](https://img.shields.io/github/downloads/RetroCoreLabs/libxmsg/total)](https://github.com/RetroCoreLabs/libxmsg/releases)

**libxmsg is a small C library that lets a microcontroller or a PC talk to a Norsk Data SINTRAN III
machine over XMSG: log in to it as a terminal, and (optionally) move files to and from it.**

![A user on telnet reaches a board running libxmsg over TCP; the board reaches a SINTRAN III machine over an HDLC line](extras/assets/overview.svg)

[What you can use it for](#what-you-can-use-it-for) · [The libraries](#the-libraries) · [Status](#status) · [Quick start](#quick-start) · [Building](#building-from-source) · [About XMSG](#about-xmsg) · [Documentation](#documentation)

The reference for every call is on the [documentation site](https://retrocorelabs.github.io/libxmsg/);
the source, issues and releases are on [GitHub](https://github.com/RetroCoreLabs/libxmsg).

```c
#include "libxmsg/xmsg.h"

/* Feed the bytes you receive, call tick with the time, read the callbacks. No threads, no sockets,
 * no allocation after start-up: the library runs the same way on an ESP32, a Pico and a PC. */
xmsg_node_feed(&node, bytes, length, now_ms);
xmsg_node_tick(&node, now_ms);
```

## How this code was written

Some of the code in this repository was written with the help of AI, mostly Claude (Anthropic).
Ronny Hansen directs the work, tests it against real hardware and emulators, and is responsible for
what is in the repository. We say so plainly so you know what you are using.

## Why it exists

A Norsk Data machine from the 1980s talks to other machines over XMSG, its own messaging system,
carried on a synchronous HDLC line. Everything rides on it: remote terminal sessions, file transfer,
the name service. So reaching a SINTRAN machine for almost any purpose means speaking XMSG.

The protocol is already implemented and proven against real machines in C# (the RetroIO packages),
but C# does not fit on a 20-dollar board that sits next to the machine and offers a telnet port. This
library is that protocol, rewritten in portable C11 for small targets, with every byte pinned to the
captures and the machine-readable protocol registry the C# work produced.

It has no sockets, no serial port, no file system and no clock of its own. The program that uses it
supplies those through small tables of function pointers, which is what lets one set of source files
serve an Arduino sketch, a Raspberry Pi Pico program and a PC test tool, and lets a unit test be the
transport.

```mermaid
flowchart TB
    APP["Your program: feeds bytes, calls tick, supplies the ports"]
    subgraph LIB["libxmsg"]
        SES["Sessions: TAD terminal, console, COSMOS file client"]
        NODE["XMSG node: datagrams, ACKs, the Flags1 count"]
        LAPB["LAPB link: ND dialect, window, retries"]
        HD["HDLC framing: flags, escapes, FCS-16"]
    end
    TR["The line: TCP to nd100x, or an HDLC line"]
    ND["SINTRAN III machine, real or nd100x"]

    APP <--> SES <--> NODE <--> LAPB <--> HD <--> TR <--> ND

    classDef ext   fill:#E91E63,stroke:#AD1457,stroke-width:2px,color:#fff
    classDef wire  fill:#3F51B5,stroke:#283593,stroke-width:2px,color:#fff
    classDef frame fill:#FFA726,stroke:#F57C00,stroke-width:2px,color:#000
    classDef core  fill:#009688,stroke:#00695C,stroke-width:2px,color:#fff
    classDef app   fill:#2196F3,stroke:#1565C0,stroke-width:2px,color:#fff

    class ND ext
    class TR wire
    class HD frame
    class SES,NODE,LAPB core
    class APP app
```

The program owns the loop. The library never blocks and never waits; it only reacts:

```mermaid
flowchart TB
    A["Bytes arrived on the line?"] -->|yes| B["xmsg_node_feed(bytes, now_ms)"]
    A -->|no| C
    B --> C["xmsg_node_tick(now_ms)<br/>timers, retries, due frames"]
    C --> D["Callbacks into your program:<br/>bytes to write, host text, state changes"]
    D --> A

    classDef frame fill:#FFA726,stroke:#F57C00,stroke-width:2px,color:#000
    classDef core  fill:#009688,stroke:#00695C,stroke-width:2px,color:#fff
    classDef app   fill:#2196F3,stroke:#1565C0,stroke-width:2px,color:#fff

    class A frame
    class B,C core
    class D app
```

## What you can use it for

- **A terminal server for a SINTRAN machine** - an ESP32 listens on TCP; each telnet client gets its
  own login session on the ND machine (the TAD protocol).
- **Bringing up and holding an XMSG link** - LAPB in the ND dialect, with the persistent datagram
  sequence SINTRAN expects to continue across your restarts.
- **COSMOS file access, optional** (`libcosmos`): fetch a file, a listing or file statistics from
  the machine, or offer it a remote directory it can copy files to and from. The storage behind that
  directory is yours to supply; the library never touches a file system.
- **An FTP front end, optional**: a socket-free FTP command core that maps LIST, RETR, STOR, DELE
  and SIZE onto the file-access operations, so any PC file manager can reach the ND machine.
- **Developing against an emulator**: everything runs first against nd100x over a TCP port.

## The libraries

Four libraries live in this repository. Each uses the one below it: **libcosmos, then libxmsg,
then libhdlc**. libxmsg_tcp is optional and only moves bytes for libxmsg.

![The four libraries, the programs that use them, and the path to a SINTRAN machine](extras/assets/library-map.svg)

| Library | Folder | CMake target | What it does | State |
|---|---|---|---|---|
| libhdlc | [src/libhdlc](src/libhdlc/README.md) | `hdlc::hdlc` | frames on a line; the ESP32-S2 line driver | in use; one Pico limitation (L-PICO) |
| libxmsg | [src/libxmsg](src/libxmsg/README.md) | `xmsg::xmsg` | link, messages, names, terminal sessions, console | in use; one terminal input gap (B1) |
| libcosmos | [src/libcosmos](src/libcosmos/README.md) | `cosmos::client`, `cosmos::server`, `cosmos::server_xmsg` (`cosmos::cosmos`: all) | files on a SINTRAN machine | client in use, defects C1 to C3; server new, matches five captures, serves our own client, and a real SINTRAN (D100) has listed, read and written files on it (S1 to S4 open) |
| libxmsg_tcp | [src/libxmsg_tcp](src/libxmsg_tcp/README.md) | `xmsg::tcp` | HDLC over TCP for PC programs | new; not yet tried against nd100x |

Every folder has its own README: [src](src/README.md), [examples](examples/README.md) and
[extras](extras/README.md) (with [tests](extras/tests/README.md), [tools](extras/tools/README.md),
[protocols](extras/protocols/README.md) and [notes](extras/docs/README.md)).

### Who uses them

| Program | Repository | Uses |
|---|---|---|
| HDLCGW, an ESP32-S2 line gateway | HDLCGW | libhdlc |
| XMSGGW, an ESP32-S2 XMSG node with telnet and FTP | HDLCGW | libhdlc, libxmsg, libcosmos |
| RC422Dev, a Raspberry Pi Pico line adapter | RC422Dev | libhdlc |
| ndmonlib's network side | ndmonlib | libhdlc, libxmsg |
| host_tad_telnet | [here](examples/host_tad_telnet/README.md) | libhdlc, libxmsg |

### How it relates to ndmonlib (libmon)

[ndmonlib](https://github.com/RetroCoreLabs/ndmonlib), whose library target is `mon`, answers the
SINTRAN III monitor calls of programs running in nd100x, nd500x and sintranx. The two solve
different halves of XMSG:

| | ndmonlib | libxmsg |
|---|---|---|
| Whose side it plays | the operating system **inside** the emulated machine: the XMSG monitor call, ports, message buffers, XROUT names | the **wire** between two machines: framing, LAPB, datagrams and their numbering |
| Needs the other | only to reach another system | never: libxmsg does not depend on ndmonlib |

```mermaid
flowchart TB
    P["A program in the emulated machine"] -->|"XMSG monitor call"| M["ndmonlib: mon<br/>ports, messages, XROUT"]
    M -->|"message for another system"| N["ndmonlib: mon_xmsg_net"]
    N --> X["libxmsg + libhdlc<br/>datagrams, LAPB, framing"]
    X -->|"bytes"| H["The host program's transport<br/>(TCP or serial)"]
    H --> O["Another SINTRAN system"]
```

Messages between programs on one emulated machine stay inside ndmonlib and use none of this
repository. Only `mon_xmsg_net`, a separate library inside ndmonlib, links libxmsg, and it is
built only when ndmonlib's `NDMONLIB_WITH_LIBXMSG` option is on. ndmonlib keeps no sockets: the
host program owns the transport. ndmonlib's `docs/plan-xmsg.md` says what is built there.

A change in libxmsg can therefore reach sintranx, nd100x and nd500x through ndmonlib.

## Status

Version 0.3.5 - the link, the datagrams and the terminal session are written, tested against
captured traffic, and run against a live SINTRAN III K machine (RetroCore's ND-100 emulator): link
up and held, login, LIST-FILES, LOGOUT and hang-up. The integration tests skip when no machine is
reachable.

- **Framing and link:** the RFC 1662 byte framer with FCS-16, and LAPB in the ND dialect (node
  number in every U and S frame, balanced bring-up, the 0x89 address for odd-length frames).
- **Datagrams:** the SINTRAN header and checksum, the sub-header, fragmentation, one Flags1 count
  per peer kept across restarts, the reachability handshake, and an ACK for every data frame.
- **Terminal session (TAD):** the CONNECT-TO ladder from the connect letter to the hang-up.
  Replayed against a complete session captured between two real SINTRAN
  machines, every frame the library sends is byte-identical to the one the real asker sent.
- **Telnet tool:** `examples/host_tad_telnet` gives each telnet client its own session.
- **COSMOS file client** (`libcosmos`): read a file, write one (create a new file, or overwrite
  one that exists), list files, get file statistics, and cancel a transfer. Checked live on D100:
  files read byte for byte, a full listing of 253 files, listings filtered by name or type
  (`:SYMB`, `:MODE`), a file overwritten with 2000, 3000 and then 500 bytes and read back each
  time, and 0-byte files read as empty.
- **Console:** one login and command line for every way a user arrives (telnet, USB, an incoming
  CONNECT-TO): users and passwords, CONNECT, LIST, NAMES, WHO, INFO, `HELP <command>` and TAB
  completion of the command word. The XMSGGW gateway runs it on an ESP32-S2.
- **TCP transport** (`xmsg::tcp`): listen or connect; tested between two library nodes, not yet
  against nd100x.
- **COSMOS file server** (`libcosmos`, new 8 December 2026): answers the five captured exchanges
  byte for byte, and serves whole files to our own client on a libxmsg node. On 9 December 2026 a real SINTRAN
  (D100) listed, read and wrote files on it; see the design document.
- **Tests, 8 December 2026:** 34 tests with libcosmos on; 31 pass and 3 need a running nd100x and
  are skipped. The GitHub build passes on Linux, Windows (MinGW) and macOS.
- **Still to come:** the ESP32 and Pico examples in this repository, the file server on a board
  (XMSGGW), and the FTP command core.

## Current limitations

Each has an entry in [extras/BUGS.md](extras/BUGS.md) with what is known and what is not.

- **B1:** TAD break strategies 2 to 6 and 8, and a mixed strategy 7 table, are not implemented.
- **C1:** the character after the apostrophe in a file name sent to open a file for reading is
  not understood.
- **C2:** the short-acknowledgement counter past 127 has not been checked against a real server.
- **C3:** a write whose data source fails leaves the file open on the server.
- **L-PICO:** libhdlc's locked ring buffer (`ring_buffer`) has no lock on the Raspberry Pi Pico.
  A Pico build that includes `ring_buffer.h` stops with an error; the Pico uses the lock-free
  `spsc_ring` (one writer, one reader), and the rest of the library builds.

A listing (LIST-FILES) and file statistics (FILE-STATISTICS) are the same walk through the
directory; statistics just names one file. The server picks the matching files:

```mermaid
sequenceDiagram
    participant C as libcosmos file client
    participant F as *FA-SERVER on the SINTRAN machine
    C->>F: letter to port 0: "*FA-SERVER" on system Dnnn
    F->>C: connection confirm
    C->>F: reserve (user and password)
    loop until the server says "end of directory"
        C->>F: next entry (the name to match, cursor)
        F->>C: one file: name, type, size, dates
    end
    F->>C: refused with 197, end of directory (the normal end)
    C->>F: release, then session finished
    F->>C: close (this frees the server's seat)
    Note over C,F: Every request and reply is also confirmed by a short acknowledgement.<br/>After the first file the client asks once for the directory and user names.
```

## Prerequisites

| # | Requirement | Needed for | How to check |
|---|---|---|---|
| P1 | CMake 3.13 or newer | Building the library and tests | `cmake --version` |
| P2 | GCC or Clang with C11 (MinGW GCC on Windows) | Everything | `gcc --version` |
| P3 | Python 3 | Regenerating the protocol headers only | `python --version` |
| P4 | nd100x with `--hdlc=1:PORT`, SINTRAN with XMSG started | The integration tests, which otherwise skip | the emulator console |

## Quick start

```bash
git clone https://github.com/RetroCoreLabs/libxmsg.git
cd libxmsg
cmake -S src -B build -DXMSG_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

To telnet to a SINTRAN machine, start nd100x with `--hdlc=1:1362`, define a link there for node
19999, and run the tool. Then `telnet localhost 2300`:

```mermaid
flowchart LR
    T["Telnet client"] -->|"TCP port 2300"| H["host_tad_telnet<br/>node 19999"]
    H -->|"HDLC frames over TCP port 1362"| E["nd100x running SINTRAN III<br/>node 100, system D100"]

    classDef app  fill:#2196F3,stroke:#1565C0,stroke-width:2px,color:#fff
    classDef core fill:#009688,stroke:#00695C,stroke-width:2px,color:#fff
    classDef ext  fill:#E91E63,stroke:#AD1457,stroke-width:2px,color:#fff

    class T app
    class H core
    class E ext
```

```bash
build/examples/host_tad_telnet/host_tad_telnet --hdlc 127.0.0.1:1362 --node 19999 \
    --peer 100 --system D100 --listen 2300
```

The tool has two modes, chosen with `--mode`:

| Mode | What a telnet client gets | When SINTRAN logs out |
|---|---|---|
| `direct` (default) | a TAD session on `--system` at once | the session is hung up and the telnet connection closed |
| `prompt` | `login:` / `password:`, then the tool's `TAD>` command line | the session is hung up and the user is back at `TAD>` |

At `TAD>`: `CONNECT <system>` (for example `CONNECT D102`), `LIST` (the routing table of the host we are linked to), `NAMES`
(the system names and named ports the host knows, as LIST-NAMES shows them), `WHO`
(the clients on the tool), `INFO` (the link: nodes, state, counters, uptime), `HELP`, and
`EXIT`/`LOGOUT`/`QUIT`, and `PASSWORD` (change your own password: old, new, again). Admins also have
`USERS` (the users, level and change flag), `ADDUSER name [admin]` (asks the password twice; the new
user must change it at the first login), `DELUSER name` (never the last admin) and `RESETPW name`
(a new password, asked twice, that the user must change at the next login); other users get
"not allowed". In both modes a dropped telnet connection hangs the TAD session up at once.

In prompt mode a telnet user moves between these states:

```mermaid
stateDiagram-v2
    [*] --> Login: telnet connects
    Login --> Login: wrong password (a short wait)
    Login --> [*]: the tries are used up
    Login --> NewPassword: logged in, must change
    NewPassword --> Prompt: new password typed twice
    Login --> Prompt: logged in
    Prompt --> Session: CONNECT system
    Session --> Prompt: SINTRAN LOGOUT, or the session ends
    Prompt --> [*]: EXIT, LOGOUT or QUIT
    Session --> [*]: telnet dropped (the session is hung up)
    Prompt: TAD> command line
    Session: TAD session on the SINTRAN machine
    NewPassword: forced new password
```

Each user has a level: **admin** (may add and delete users, reset any password, change settings)
or **user** (may use ND sessions and change their own password). A user marked "must change" is
asked for a new password twice right after the login, and the users file is written before `TAD>`
shows; an empty password, the old password again, or two entries that differ are refused.

Other switches:

| Switch | Default | Meaning |
|---|---|---|
| `--users FILE` | `host_tad_telnet.users` | the users for prompt mode; when the file is missing or holds no user, prompt mode creates it with the default admin (name `admin`, password `admin`, must change) and prints a warning |
| `--esc-ms N` | 50 | an ESC with no other byte within N ms is the escape key (the host breaks the running program); 0 = ESC is always text |
| `--term-type N` | 0 | the terminal type sent to the host, decimal |
| `--user NAME` | `TELNET` | the user name TADA shows for the session, at most 16 characters |
| `--raw-keys` | off | typed bytes go without the parity bit |

Users are kept with a PBKDF2-HMAC-SHA256 hash (random 16-byte salt, 100000 iterations), one line
each: `name:pbkdf2-sha256:<iterations>:<salt hex>:<hash hex>:<flags>`, where `<flags>` is `admin`
or `user`, optionally followed by `,change` (for example `admin,change`: must set a new password at
the next login). A line without the flags field, from an older file, reads as `user` with no change
needed; the tool always writes all six fields. Lines starting with `#` are comments. Manage them
without a running tool:

```bash
host_tad_telnet --add-user NAME [--admin] [--users FILE]  # asks the password twice, echo off; level user unless --admin
host_tad_telnet --del-user NAME [--users FILE]            # refuses to delete the last admin
host_tad_telnet --list-users [--users FILE]               # name, level, and "must change password"
host_tad_telnet --reset-password NAME [--users FILE]      # new password twice; must change at next login
```

The password hash runs through a replaceable function (`auth_hash_set_port()` in
`src/libxmsg/auth/auth_hash.h`), so a board can use a faster implementation, such as mbedTLS on
the ESP32 SHA hardware; without one the library's own PBKDF2 is used. The header describes how.

## Building from source

The CMake entry point is `src/CMakeLists.txt`; the file at the repository root only forwards to it.

| Option | Default | Meaning |
|---|---|---|
| `XMSG_WITH_COSMOS` | OFF | Also build `libcosmos`, the COSMOS file-access client |
| `XMSG_WITH_FTP` | OFF | Also build the FTP command core (needs `XMSG_WITH_COSMOS`). Reserved: no FTP code exists yet |
| `XMSG_WITH_TCP` | ON when top level | Also build `xmsg::tcp`, HDLC over TCP (listen or connect) for PC programs, `src/libxmsg_tcp/xmsg_tcp.h`; the core library has no sockets |
| `LIBXMSG_WITH_XMSG` | `ON` | `OFF` builds only libhdlc (`hdlc::hdlc`), for a project that needs the HDLC code alone |
| `XMSG_BUILD_TESTS` | ON when top level | The CTest unit tests |
| `XMSG_WERROR` | OFF | Every warning is an error (CI turns this on) |
| `XMSG_MAX_SESSIONS`, `XMSG_MAX_PEERS`, `XMSG_LAPB_N1`, ... | see `src/libxmsg/xmsg_config.h` | Compile-time sizes; they decide the whole RAM footprint |

**From another CMake project:** `add_subdirectory(external/libxmsg)` and
`target_link_libraries(app PRIVATE xmsg::xmsg)`.

**Arduino:** the repository is an Arduino library (`library.properties` at the root, sources under
`src/`). Add it to the IDE from the repository URL or from a release zip.

**Raspberry Pi Pico:** a Pico SDK project adds the repository with `add_subdirectory` and links
`xmsg::xmsg`. There is no Pico example here yet; RC422Dev shows a Pico build that uses libhdlc alone.

## About XMSG

XMSG is the message-passing system of SINTRAN III, the operating system of the Norsk Data ND-100 and
ND-500 minicomputers that ran Norwegian universities, industry and defence through the 1980s. Tasks
on one machine send messages to named ports on another; the terminal-access service (TAD), the
COSMOS file servers and the routing service are all just tasks holding ports. Between two machines
the messages travel as datagrams over LAPB, a thin point-to-point link layer on a synchronous HDLC
line. The machines are gone from service but not from existence: emulators run their disks, and a
few real ones still power up, and this library is how a modern device joins their network.

```mermaid
flowchart TB
    SVC["Services: TAD terminal access, COSMOS file servers, routing<br/>(tasks holding named ports)"]
    XM["XMSG datagrams<br/>14-byte SINTRAN header, checksum, a count per peer, an ACK for each"]
    LP["LAPB<br/>numbered frames, window, retries; the node number in every control frame"]
    HL["HDLC line<br/>flags, escapes or bit stuffing, FCS-16"]
    SVC --> XM --> LP --> HL

    classDef core  fill:#009688,stroke:#00695C,stroke-width:2px,color:#fff
    classDef media fill:#9C27B0,stroke:#7B1FA2,stroke-width:2px,color:#fff

    class SVC,XM,LP core
    class HL media
```

A terminal session (what SINTRAN's CONNECT-TO does, and what the library's TAD asker does) runs
this ladder. Each data frame is also answered with an XMSG acknowledgement, not drawn:

```mermaid
sequenceDiagram
    participant A as libxmsg TAD asker
    participant T as *TADADM on the SINTRAN machine
    participant S as The session port
    A->>T: letter to port 0: "*TADADM" on system Dnnn
    T->>A: accept (from the *TADADM port)
    A->>T: session setup
    T->>A: port assignment: the session port
    S->>A: DUMM
    A->>S: terminal setup, then ESCA
    S->>A: ESRS, and RESE (each answered with RECO)
    S->>A: banner, prompt, RFI: the user may type
    loop while the user works
        A->>S: typed text (BDAT)
        S->>A: the host's text
    end
    A->>S: DCON: hang up
```

### Where XMSG came from

XMSG was built for direct links between machines: an HDLC line, or Norsk Data's Megalink
interface. The link layer on those lines is XLAP, the "Mini LAPB" this library speaks. For years
that was all there was. Norsk Data's Ethernet hardware and software came later, in the
early-to-mid 1980s. The exact year is not dated in any manual we hold: 1983 or 1984 is a guess.
Until then, a SINTRAN machine talked to another SINTRAN machine over an HDLC line, or not at all.

Megalink (ND 734) uses the same HDLC frame format as the ordinary HDLC DMA card (ND 730), but adds
a busy line for flow control. That lets it reach about 983 kbit/s full duplex between two Megalink
cards, against 307 kbit/s for the plain HDLC DMA card. The older HDLC card, driven by the CPU
instead of DMA, topped out at 19.2 kbit/s. All of these are point-to-point links. Leased and public
lines between sites were far slower, from 9.6 up to about 64 kbit/s.

When other networks did come, XMSG did not change. The COSMOS Programmer Guide says XMSG "allows
one to replace an HDLC/Megalink with any other network that offers the same facilities". It does
that with a network server: a program that takes the frames XMSG would have sent over the line and
carries them over another network. There were three of them:

- **X.25**, for wide-area networks, part of the COSMOS X.25 Option. Its Operator Guide is dated
  January 1984, and it replaces an older X.25 guide that we do not have. So X.25 came earlier, but
  we cannot say when.
- **X.21**, also for wide-area networks. Its Operator Guide is dated June 1984.
- **Ethernet**, for a local network.

So the HDLC line is not a side road. It is the way XMSG worked first, and for some years the only
way it worked. A device that speaks XMSG over HDLC, as this library does, joins the network
the way the machines themselves first did.

## Releases

Each release on the [releases page](https://github.com/RetroCoreLabs/libxmsg/releases) carries:

| Artifact | What it is | How it is built |
|---|---|---|
| `libxmsg-vX.Y.Z.zip` | The Arduino library: `library.properties`, `LICENSE`, `README.md`, `src/` and `examples/` | `zip` in `.github/workflows/release.yml`, after the build and tests pass once more |
| `SHA256SUMS.txt` | The checksum of the zip | `sha256sum` over the zip |

### Cutting a release

The version is in three files and they must agree: `version=` in `library.properties`,
`project(libxmsg VERSION ...)` in `src/CMakeLists.txt`, and the `XMSG_VERSION_*` macros in
`src/libxmsg/xmsg_config.h` (the smoke test checks the macros against each other). Then:

```bash
git tag -a v0.3.5 -m "libxmsg 0.3.5"
git push origin v0.3.5
```

The release job stops without publishing if the tag does not match `library.properties` and
CMake, or if the build or a test fails.

## Documentation

- The documentation site, [retrocorelabs.github.io/libxmsg](https://retrocorelabs.github.io/libxmsg/):
  one page per header, made from its comments, an index of every call, and the notes below.
- The protocol registry this library is generated from: `extras/protocols/` (a vendored copy; the
  original lives in the RetroIO and NDInsight repositories).
- The C# reference implementation: the `RetroIO.Protocols.Xmsg` packages in the RetroIO repository.
- The nd100x emulator, whose `--hdlc` option is the test transport: the nd100x repository.
- libhdlc (`src/libhdlc`, moved in from RetroCoreLabs/libhdlc on 2026-11-10 with its history): ALL
  the HDLC code - bit-level framing, CRC-16, the RFC 1662 byte framing, ring buffers. It is its own
  CMake target, `hdlc::hdlc`, and its own header, `libhdlc.h`; its notes are in
  [extras/docs/libhdlc/](extras/docs/libhdlc/README.md).

## Contributing

See [CONTRIBUTING.md](.github/CONTRIBUTING.md). Security problems go through
[SECURITY.md](.github/SECURITY.md), never a public issue.

## Acknowledgements

The wire formats come from captures of real ND machines and from reading SINTRAN's own sources and
manuals, work recorded in the NDInsight repository. The HDLC bit-stuffing logic on the synchronous
line side of the companion gateways comes from Mattis Lind's SDLCBridge.

## Licence

MIT. See [LICENSE](LICENSE).
