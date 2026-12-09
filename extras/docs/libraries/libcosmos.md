# libcosmos: files on a SINTRAN machine

![libcosmos: the client and the server of COSMOS file access](../../assets/libcosmos-map.svg)

## Why it is here

COSMOS is the part of SINTRAN that moves files between machines. On a SINTRAN machine
`COPY-FILE` and `LIST-FILES` can name a file on another system; behind that, two programs talk
over XMSG: a file-access client and a file server (`*FA-SERVER`). libcosmos is both. With the
**client** a PC tool reads, writes and lists files on a SINTRAN machine. With the **server** the
machine reads and lists files that live somewhere else: a folder on a PC, an SD card on a board.

It is three libraries, so a program takes only what it needs:

| CMake target | What it holds | Needs |
|---|---|---|
| `cosmos::common` | QFORM, the password fold, the message layouts | nothing |
| `cosmos::client` | the client, `fa/fa_client.h` | common, libxmsg |
| `cosmos::server` | the server, `fa/fa_server.h`, with no carrier | common |
| `cosmos::server_xmsg` | the server on a libxmsg node, `fa/fa_server_xmsg.h` | server, libxmsg |

`-DXMSG_WITH_COSMOS_CLIENT=ON` and `-DXMSG_WITH_COSMOS_SERVER=ON` switch the sides on;
`-DXMSG_WITH_COSMOS=ON` does both, and `cosmos::cosmos` links everything that is on.

## What it does

**The messages.** Every file-access message carries a stream of tagged values called QFORM
(`qform/qform.h`): each value starts with a tag byte that says what it is and how long. The
request and reply layouts (`fa_requests.h`, `fa_replies.h`), the envelope with its counters and
tokens (`fa_envelope.h`) and the password fold sit beside it. SINTRAN keeps a password as one
16-bit word (rotate left 3 and add each character, with letters made upper case); a request
carries that word, never the text. It is not a cryptographic hash: the word is as good as the
password.

**The client** walks the ladder a real SINTRAN client walks: reserve, open, set the block size,
ask for file information, then read or write blocks of 2048 bytes, close, release, session
finished. A listing and file statistics are the same walk through the directory; statistics names
one file. A refusal ends the work, but the client still releases, so the server's seat comes back.
What it can do now: read a file, write one (create a new file, or overwrite one that exists),
list files, get file statistics, and cancel a transfer.

**The server** answers the requests of a client. It opens no files and decides no access rights:
it hands each request to your **storage** function as a *job* (check user, open, read block,
write block, next entry, close ...), and the answer goes back to the client. A job can be
answered inside the call, as a PC does, or later with `fa_server_job_done()`, as a slow SD card
on a board does. At most one job per conversation is outstanding. Nothing is allocated: the
program gives the server one seat per conversation, and a seat holds one 2048-byte block.

The server does not know how messages travel. A **carrier** hands it the connect letter and every
later message body and sends what the server gives it through `deliver`. `server_xmsg` is the
carrier for a libxmsg node: it gives each conversation its own session and port. ndmonlib's
network side is a second carrier, on its own XMSG ports.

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
    Note over C,F: Every request and reply is also confirmed by a short acknowledgement.
```

The 197 at the end is the normal end of a directory, not an error. Reading a file adds, after
each read reply, two 1032-byte data messages (the block in two halves), each acknowledged.

## Using it from a client tool

`fa_client_read()`, `fa_client_write()` and `fa_client_list()` start the work on a libxmsg node
and report through callbacks (opened, data, done, directory, entry). See
[client recipes](client-recipes.md).

## Using it from a server tool

Fill in a `FaServerStorage` (one function, `run(ctx, job)`), give the connector some seats and
ports, and call `fa_server_xmsg_offer()` from the node's `on_letter`. See
[server recipes](server-recipes.md).

## How it is tested

- The server answers the **five captured exchanges byte for byte** (`extras/tests/vectors/fa_*.h`),
  and serves whole files to our own client on a libxmsg node, over a memory pair and over TCP.
- The client was checked live on D100: files read byte for byte, a full listing of 253 files,
  listings filtered by name or type, a file overwritten with 2000, 3000 and then 500 bytes and
  read back each time, and 0-byte files read as empty.
- A real SINTRAN (RetroCore's D100, on a private copy of its disc) was the client of our server on
  9 December 2026: `LIST-FILES` listed both files we serve, `COPY-FILE` read one (3,000 bytes; the
  bytes were not compared on our side), and `COPY-FILE` wrote one that our server saved,
  identical byte for byte to the file it had served. Each run found things the captures had not
  shown; they are in the [design document](../cosmos/file-server-design.md#54-step-4-results-9-december-2026).

## What is not finished

Defects C1 to C3 (client) and S1 to S4 (server) are in [Known defects](../../BUGS.md). In short:
the character after the apostrophe in a file name sent to open a file is not fully understood
(C1), the short-acknowledgement counter past 127 is unchecked against a real server (C2), a write
whose data source fails leaves the file open on the server (C3). The server's real-machine
measurements are partial, and the board version (XMSGGW) is not built. The client cannot yet
delete or rename a file, and it refuses to write an empty file (no capture shows how SINTRAN
writes one).
