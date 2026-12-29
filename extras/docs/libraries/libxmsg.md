# libxmsg: the XMSG node

![The layers of one libxmsg node](../../assets/libxmsg-map.svg)

## Why it is here

XMSG is how SINTRAN III machines send messages to each other. A tool that wants to log in to a
SINTRAN machine, or fetch a file from it, has to **be one of those machines on the link**: bring
the link up, number every message the way SINTRAN expects, acknowledge what arrives, and answer
the name and route questions the machine asks. libxmsg is that node. It runs the same on an
ESP32, a Pico and a PC, because it asks your program for everything it cannot know.

## What it does

| Part | What it does |
|---|---|
| `lapb` | The link between two machines: the ND dialect of LAPB. It brings the link up, numbers the frames, and resends what is not acknowledged. |
| `sintran` | The 14-byte header in front of every datagram, with its checksum. |
| `xmsg` | The node: datagrams, sessions, ports, fragments, the acknowledgement for each data frame, and the message count kept for each peer machine. |
| `xrout` | Names and routes (the XROUT service): which port a named server such as `*FA-SERVER` listens on. |
| `tad` | Terminal sessions, in both directions: your tool asks to connect to a terminal on SINTRAN (the asker), or a SINTRAN user connects to you (the responder). |
| `term` | Telnet and command-line handling for a terminal. |
| `auth` | Users, passwords and the login dialogue. |
| `console` | The login and command line a gateway shows, for every way a user arrives (telnet, USB, an incoming CONNECT-TO). |
| `log` | The one channel for diagnostics. |

## How it works

From the top of the picture down: a message from your tool goes through a **session** to the
**node**, which puts the SINTRAN header on it and hands it to **lapb** as a frame. lapb numbers
it and gives it to the **byte framer** from [libhdlc](libhdlc.md), and the bytes go out through
the transport you supplied. Received bytes climb the same way.

**The program supplies four things** (`xmsg_ports.h`), once, at start:

| Port | What it is for |
|---|---|
| transport | `write(bytes)`. It must not block: it returns how many bytes it took, 0 when full, negative when the transport is gone. The node keeps the rest and retries from its tick. |
| clock | The time in milliseconds, passed to every call. |
| Flags1 store | Where the outgoing message count for each peer is kept. SINTRAN expects our count to *continue* after a restart: a number behind what the machine expects is dropped without a word, a number ahead is refused with an error we can recover from. |
| log | A function that takes one line. |

Any of them may be NULL and the library does less, as each field says. They are tables of function
pointers, not link-time names, so one program can run two nodes on two transports, and a test can
be the transport itself.

**The loop is yours.** libxmsg has no thread. Your program calls:

- `xmsg_node_feed()` with the bytes that arrived;
- `xmsg_node_tick()` regularly, so timers run and queued frames go out;
- `xmsg_node_link_start()` when a peer appears, `xmsg_node_transport_lost()` when it goes.

When the transport is lost, the node drops what was on the line: the link window and the acknowledgements waiting to go out. It keeps no list of sent letters and has no resend timer; the caller keeps the body and the Flags1 of a letter it sent (`flags1_used` from `xmsg_node_send_commit()`). The node's count to the peer survives the cut, so once the link is ready again the caller sends the letter again with `xmsg_node_send_repeat()` at the same number. A repeat spends no number. A real SINTRAN does the same, 19.9 s after the first send.

`xmsg_node_is_ready()` says when the link is up and datagrams may flow. Framing is a setting of
the node: `XMSG_FRAMING_ASYNC` for a byte stream (TCP, USB serial), `XMSG_FRAMING_RAW` for line
hardware that already frames and checks the FCS.

Sizes are compile-time (`xmsg_config.h`), and nothing in libxmsg allocates memory.

## Using it from a client tool

A client tool starts a conversation with SINTRAN. The two it supports here:

- **A terminal session**, the CONNECT-TO ladder from the connect letter to the hang-up, with the
  `tad` asker. [`examples/host_tad_telnet`](../../../examples/host_tad_telnet/README.md) gives each
  telnet client its own session on a SINTRAN machine.
- **A file operation**, through [libcosmos](libcosmos.md), which sits on a node.

See [client recipes](client-recipes.md).

## Using it from a server tool

A server tool waits for SINTRAN to come to it. The node reports every letter that arrives on
port 0 to your `on_letter` callback; a server library (libcosmos's file server) takes the ones
meant for it. When SINTRAN sends data to a port you have not opened, the node answers with the
error SINTRAN expects; the `port_open` callback lets the host say which ports it has open. The
`console` and the `tad` responder serve a user who connects to you. See
[server recipes](server-recipes.md).

## How it is tested

Against captured traffic, between two library nodes, and live against a SINTRAN III K machine
(RetroCore's ND-100 emulator): link up and held, login, LIST-FILES, LOGOUT and hang-up. A complete
session captured between two real SINTRAN machines was replayed, and every frame the library sends
is byte-identical to the one the real asker sent. The live tests skip when no machine is
reachable. Details: [Status in the README](../../../README.md#status).

## What is not finished

- **B1:** TAD break strategies 2 to 6 and 8, and a mixed strategy 7 table, are not implemented.
- The ESP32 and Pico examples are still to come.

All open defects: [Current limitations](../../../README.md#current-limitations).
