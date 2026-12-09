# COSMOS file server: design

Status: written 7 December 2026. Steps 1, 2 and 3 (section 5) done 8 December 2026; results in
sections 5.1 to 5.3. The server (`src/libcosmos/fa/fa_server.*`) matches the five captures and
carries whole files to our own client on a libxmsg node (`fa_server_xmsg.*`); it has not yet
talked to a real SINTRAN.

## 1. What it is for

A COSMOS file server answers SINTRAN's file access: a SINTRAN user runs `COPY-FILE`,
`LIST-FILES` or `FILE-STATISTICS` naming a file on another system, and that system's
`*FA-SERVER` serves the file. We want our own server, in C, so that:

- **sintranx** can be a file server, to other machines and to programs on its own emulated
  machine (its plan, `src/docs/plan-tadadm-cosmos.md` in the sintranx repository);
- **a Pi Pico or ESP32 board** can serve files from its flash or an SD card to a real ND.

One server, both places. Before 8 December 2026 libcosmos had the **client** side only (read,
write and list files on a SINTRAN machine).

## 2. Where the requirements come from

| Source | What it gave | Checked by me |
|---|---|---|
| Ronny, 2026-12-07 | client and server as separate libraries, maybe with a shared one, so a small board can take only what it needs | his decision |
| The sintranx session, 2026-12-07 | the requirements in section 4 | no: its statements |
| The retroio session | its C# server, read from its code, bug list and history, nothing run (2026-12-07) | section 7 |
| This repository's captures, `extras/tests/vectors/fa_*.h` | every message of a read, write, listing, statistics and refused open, both directions, between two real SINTRAN machines | yes: they exist and the client tests replay them |

## 3. Three libraries

Today `cosmos::cosmos` holds everything. Of its files, **only the client
(`src/libcosmos/fa/fa_client.*`) uses libxmsg**: the message formats, QFORM, the password fold
and the text forms depend on nothing but each other (read from their `#include` lines).

| Library | CMake target | Holds | Needs |
|---|---|---|---|
| COSMOS common | `cosmos::common` | message head and counters, QFORM, password fold, text forms, error numbers, and the message layouts both sides share | nothing |
| COSMOS client | `cosmos::client` | today's client | common, libxmsg |
| COSMOS server | `cosmos::server` | the new server | common only |
| Server on libxmsg (small) | `cosmos::server_xmsg` | connects the server to a libxmsg node | server, libxmsg |

- **Build switches:** `XMSG_WITH_COSMOS_CLIENT` and `XMSG_WITH_COSMOS_SERVER`, each pulling in
  common. The existing `XMSG_WITH_COSMOS` stays as "both", so XMSGGW and others keep building.
- **The request and reply files stay whole in common** (changed 8 December 2026 from "split each
  file by direction"). A request and a reply have the same head (envelope, `92 <op> 92 <seq>`),
  so the server reads requests with the existing parser in `fa_replies.c` and builds its replies
  in `fa_server.c` with QFORM. Step 1 showed that unused functions cost a board nothing, so
  splitting the files by direction would not save flash.
- **Arduino:** the IDE compiles every file under `src/`, whatever the sketch uses. What reaches the
  board is decided at link time, and step 1 measured it (section 5.1): files and functions a
  sketch does not call are left out, so the server needs no per-file guards for boards.

## 4. The server's shape

### 4.1 Not tied to the carrier

The protocol part does not know how messages travel. It takes a message in (bytes, and a number
for the conversation it belongs to) and hands messages out through a callback; the carrier tells
it when a message it sent was received or refused.

Two carriers use it:

```mermaid
flowchart TB
    S["cosmos::server<br/>the protocol: steps, replies, limits"]
    A["cosmos::server_xmsg<br/>on a libxmsg node (a board, a PC tool)"]
    B["in ndmonlib<br/>on its own XMSG ports (sintranx, nd100x)"]
    ST["Storage and password check<br/>(supplied by the program)"]
    A --> S
    B --> S
    S --> ST
```

- **On a libxmsg node** (boards): the small adapter registers the name `*FA-SERVER`, answers the
  connect letter and passes messages both ways.
- **In ndmonlib** (sintranx): ndmonlib hosts the server on its own XMSG ports, so a program on the
  same emulated machine reaches it with no line, and a remote one through ndmonlib's network side.
  That adapter belongs to ndmonlib, not to this repository.
- With the server switched off, nothing registers `*FA-SERVER` (sintranx's requirement, so the
  real SINTRAN file server can run instead).

### 4.2 Storage is the program's

The server opens no files and decides no access rights. The program supplies a table of
operations in SINTRAN terms (from sintranx's list):

| Operation | What it means |
|---|---|
| check user | user name and password: allowed or refused, with the SINTRAN error |
| open | a SINTRAN file name with an access type (read, write, create) |
| read, write | by block |
| set end of file, close | |
| next entry | the next file of a user matching a name, for listings and statistics |
| directory and user names | the names a listing shows |
| create, delete | later steps |

Each answer carries a SINTRAN error number when it fails, which the server passes on unchanged.
sintranx puts this on its own file layer (rights, quotas, side files); a board puts it on a flash
or SD card file system.

### 4.3 Slow storage

A storage call may answer **inside the call** (a PC) or **later** (a slow SD card on a board): the
program then calls `done` with the result when it has it. While the server waits it keeps
acknowledging and answering everything else, and at most one storage call per conversation is
outstanding. The server has no threads of its own: on a board the program decides which task or
core does the storage work (on the ESP32-S2, a low-priority task; on a two-core chip, the other
core).

### 4.4 Limits and memory

- Default limits from sintranx: **4 servers, 29 open files each**; the program may set others.
  (The 4 and 29 come from the COSMOS operator guide via sintranx; not checked by me.)
- Everything is in arrays the program provides or sizes at compile time; nothing is allocated
  while running (the house rule for this repository).
- A board would set much smaller limits, such as 1 server and 2 open files.
- **Memory per conversation: not measured for the server** (it does not exist yet). A block is
  2,048 bytes and leaves as two 1,024-byte data messages, so one block buffer per active
  conversation may be the largest item: a guess until the server's own state can be measured.
  For comparison, the client's state is 584 bytes (section 5.1).

## 5. How it is proven

Each step has a test that can fail, and nothing is written from a guess (a field we have not
seen a real server send is a defect entry, not a default value).

1. **Measure:** how much a board build grows with a library linked but unused, and with it used.
2. **Replay the captures from the server's side:** feed the client's captured messages in, and
   the server must send the real server's captured messages back **byte for byte**, with the
   storage answering from a table. All five captures (read, write, listing, statistics, refused
   open).
3. **Our client against our server**, in memory and over TCP, including slow storage and lost
   frames.
4. **A real SINTRAN as the client:** nd100x running SINTRAN copies a file from our server and
   lists our files.
5. **sintranx:** its ndmonlib adapter, and the capture of a real SINTRAN file server it offers
   (a lane-2 recording), for anything the five captures do not show.
6. **A board:** XMSGGW serving from flash, then SD card, on the bench against the real ND.

Test partners that are available (Ronny, 2026-12-07):
- **RetroIO's file server, inside RetroServer.** It works, so our CLIENT can always be tested
  against it, and our server can be compared with it on the same requests. Needs some setting up
  before the tests (what exactly: to be written down when it is first done). It is a second
  implementation, not the authority: agreeing with it catches regressions, it does not prove
  that we behave as SINTRAN does.
- **SINTRAN itself on the nd100x emulator** (D100, D102 or another configured machine), as the
  client in step 4 and as a real file server for the client. This is the authority.

Order of operations, from sintranx: connect, reserve, listing, open, read, close first; then
write, create, delete.

### 5.1 Step 1 results (measured 8 December 2026)

The two firmwares in the HDLCGW repository make a ready pair: **HDLCGW** uses only libhdlc,
**XMSGGW** uses libxmsg and the COSMOS client. Both were built with Arduino ESP32 core 3.3.12 for
the LOLIN S2 mini, against libxmsg at 874f379 (not the older copy pinned in HDLCGW), and the
sizes were read from the linker's map file, per object file of the library.

- **Linked but unused costs nothing.** Arduino builds the whole library into one archive
  (`dot_a_linkage=true` in `library.properties`), and the linker takes only the object files a
  sketch calls. HDLCGW's image holds 0 bytes from libcosmos and 0 from libxmsg's message code;
  only the seven libhdlc files it uses are in it.
- **Unused functions inside a used file are left out too.** In XMSGGW the linker dropped
  `fa_client_state` and `fa_build_data_message`, which it does not call.
- **The COSMOS client, used, costs 12,782 bytes of flash:**

| File | Flash bytes |
|---|---|
| `fa_client.c` | 6,625 |
| `fa_requests.c` | 2,375 |
| `fa_replies.c` | 1,472 |
| `fa_text.c` | 1,267 |
| `qform.c` | 758 |
| `fa_envelope.c` | 232 |
| `sintran_password.c` | 53 |

- **Static RAM from those files: 0 bytes.** The client's state is a `FaClient` of 584 bytes
  (measured with the board's compiler), which the program supplies; XMSGGW puts it in PSRAM.
- XMSGGW's whole image is 1,099,779 bytes of 1,310,720 (83%); HDLCGW's is 1,010,083 (77%).

What this means for the design: the split into libraries in section 3 is for the build switches
and for programs that use CMake; it is not needed to keep a board's flash small. A board that
serves files pays only for the server code it calls.

### 5.2 Step 2 results (8 December 2026)

- **Built:** `cosmos::common` and `cosmos::client` split out of the old single library (no change
  in behaviour; every earlier test still passes), and `cosmos::server` (`fa_server.h`,
  `fa_server.c`), which needs only common.
- **Proven:** `extras/tests/test_cosmos_server.c` feeds every client message of the five
  captures to the server, and the server's messages equal the real server's, in order. The
  storage answers from the capture (the file's bytes, object entries, directory entry), so what
  is checked is the server's own part: replies, counters, tokens, the short acks, where each
  value sits. 1,257 checks. The test links the server without libxmsg.
- **Not compared, each with a reason the test checks:** the pad byte that makes a message even
  (a real server leaves old buffer content there), and in the user reply the bytes after the
  name's apostrophe, which the test shows are equal to the real server's previous reply at the
  same offsets (left over in its buffer). Ours are zeros in both places.
- **The test can fail:** three deliberate breakages (a wrong constant in the walk reply, a wrong
  bit on a data message's counter, a wrong word in the close) each made it fail.
- **Also run:** the same five with storage that answers later (slow storage); a repeated letter
  (same confirm, no new seat); a repeated request (same answer, no second storage call); a full
  server; a request it does not know; a message for no conversation. Clang with warnings as
  errors, and the address and undefined-behaviour checkers: clean.
- **What it does not do yet:** BUGS.md S1 to S4. Anything no capture shows is acknowledged and
  never answered, so it fails where it can be seen instead of being answered with a guess.
- **A disagreement found on the way:** the listing capture's walk cursor counts 0001, 0002, ...
  (the next object index), as `fa_requests.h` says. The xmsg-decode notes say the cursor stays
  0000 after the first request. The server follows the capture.

### 5.3 Step 3 results (8 December 2026)

- **Built:** `cosmos::server_xmsg` (`fa_server_xmsg.h`, `fa_server_xmsg.c`), the server on a
  libxmsg node. The program's `on_letter` hands it each port-0 letter; a letter for
  `*FA-SERVER` gets a session whose port is the conversation's session port. Every frame it sends
  is 82/84 (frame flags / role), as all 96 of D102's file-access frames with a sub-header in
  `capture-read.txt` are (counted 8 December 2026). It sends one frame per conversation at a
  time and waits for the node to report it delivered; a real server sends its ack, reply and
  first data message in one burst. That is slower, but the bytes on the wire are the same.
- **Two connector faults found by reading, fixed before the test ran:** (1) the server frees a
  seat when session finished comes in, while its close is still on the way, so a new letter can
  take that seat at once; ports are therefore a pool of their own, not one per seat, and the new
  conversation gets another port. (2) A data message takes its bytes from the seat's block when
  it is sent; a copy queued for a repeated request is dropped once the seat has moved on to
  another request (the block then holds other bytes, and the client only asks again after it
  has both halves).
- **Two small additions to `cosmos::server`:** `fa_server_is_letter()` (the letter check, now
  shared) and `fa_server_forget()` (give a seat back when the carrier cannot take the
  conversation).
- **Proven:** `extras/tests/test_cosmos_loop.c`, our client on node 100 against our server on
  node 102, with a file store in the test. Whole files, byte for byte: a 3-block read; a 7000-byte
  write read back, with its length set at the end; a second create of the same name refused with
  62; a missing file (46) and an unknown user (48) refused; a listing of three files with the
  directory and user names; two conversations at once; five reads back to back on one seat; a
  letter arriving while another conversation's close is still in flight (the test measures that
  this really happened); every storage job answered 30 ms later; and the read and write again
  with every 7th frame lost and every 11th sent twice, both ways. Read, write and listing also
  run over a loopback TCP connection. After every case: no seat, no port and no file left open.
  381 checks.
- **The test can fail:** two deliberate breakages each made it fail: every data message sending
  the first half of the block (9 checks), and a closing port taken as the live one (5 checks).
  The second was only caught after the in-flight-close case was added. Before that, all frames
  from one client arrive in order, so a client's acknowledgement of a close always came ahead
  of its own next letter.
- **What the lost frames did NOT test:** the link layer (LAPB) put back every lost and doubled
  frame by itself. In every run the connector's own counters stayed at 0: no frame sent again
  after XENSE, a peer restart or an acknowledgement timeout, and no stale data message dropped.
  Those paths are written but not yet exercised by any test (BUGS.md S4).
- **Also run:** clang with warnings as errors under WSL, and the whole suite there and with
  MinGW: 34 tests, 31 pass, 3 skipped (they need a running nd100x).

### 5.4 Step 4 results (9 December 2026)

A real SINTRAN (RetroCore's D100, a private copy of its disc, node 100) was the client; our
server ran as system 19999 on the second HDLC line, test `test_nd100x_fa_server`. Three
commands, each typed at the SINTRAN console:

- **`LIST-FILES D19999(SYSTEM).`** listed both files we serve. This was the first run against a
  real SINTRAN and worked at once.
- **`COPY-FILE (SYSTEM)RCCOPY:TXT,D19999.(SYSTEM)RCLIVE:TXT`** (read). SINTRAN's own statistics
  for the new file say 3,000 bytes, 2 pages; the bytes were not compared on this side.
- **`COPY-FILE D19999."(SYSTEM)RCWRITE2:TXT",(SYSTEM)RCCOPY:TXT`** (write, quotes mean create).
  Our server saved 3,000 bytes, identical to the file it had served (compared byte for byte).

What the real SINTRAN does that the captures did not show, each one found by a failed run:

- The open names the file with the user in front: `(SYSTEM)RCLIVE:TXT`. The captured opens
  never had it. The server now splits it off into the job's user.
- The read uses the access character `V`, the write `E` or `2`. (BUGS.md C1 lists the characters
  seen; these are new.)
- To create, the quotes can sit after the user: `(SYSTEM)"RCWRITE:TXT"`. The first write open was
  `(SYSTEM)"RCWRITE:TXT"` with access `E` and we answered "no such file" (46); SINTRAN then
  sent a second open, which our server logged as a create, and the write went through. Why
  SINTRAN sent the second open is not known (NOT VALIDATED). The server now treats quotes after
  the user as create, so the first open succeeds.
- SINTRAN's expected receive count for us did not match our stored count, so the test sends a
  reachability request first (`xmsg_node_resync`). Whether D100's shown "257" is octal or
  decimal is still not checked.

Both fixes have a loop test that fails without the fix (checked by turning the fix off).

Not run: the link was never made to lose frames in this step, so the resend paths were
untested then. Since then (9 December 2026) the peer-restart resend has a test; the XENSE,
no-acknowledgement and stale-data paths do not (BUGS.md S4).

### 5.5 The real server's directory entries (9 December 2026)

Measured with our client (`test_nd100x_fa`, listing of all of SYSTEM's files) against the real
COSMOS file server on a private copy of D100: 255 files, result 0, 522 frames each way, no XENSE
resend. The copy needed TAD (`START-TAD`) and then the COSMOS start file
(`MODE (PACK-ONE:COSMOS-BASIC)COS-START-E04:MODE,,`), which starts the file server; it ends with
`SET-UNAVAILABLE`, so `SET-AVAIL` follows in the same session. Words below are as our parser
reads them from the 64-byte entry (header, access, attributes, device, file pointer):

| Count | Header | Access | Attributes | Device | Pointer |
|---:|---|---|---|---|---|
| 103 | 9000 | 04F7 | 0008 | 0000 | 400078DA |
| 82 | 9000 | 07FF | 0008 | 0000 | 400078DA |
| 23 | 9000 | 043F | 0008 | 0000 | 400078DA |
| 11 | 9000 | 04F7 | 0008 | 0000 | 000078DA |
| 7 | 8000 | 04F7 | 0010 | 0000 | 000078DA |
| 5 | 9000 | 07FF | 0010 | 0000 | 000078DA |
| 4 | 8000 | 1CFF | 0004 | 03D9 | 000078DA |

(the other 16 combinations occur once to three times each.) What this shows:

- **Header:** 9000 on most entries, 8000 on peripheral entries and on some files of 0 bytes, and **A000 once**: the entry `COSMOS-SPOOLING` (attributes 0002, device
  03D9, access 04F7). So bit 13 was seen on one entry out of 255; what it means is not known.
- **Pointer:** 400078DA on 211 entries, all with attributes bit 0008 (indexed); 000078DA on the
  other 44; the low half 78DA is the same on all 255. **Exception to "the top bits repeat the
  attributes":** 15 entries have attributes 0008 and pointer 000078DA (for example the first of
  three entries named `RCVER:DATA`, which has 0 bytes). NDInsight's earlier statement that the two
  never disagree does not hold on this machine.
- **Byte counts:** 0 appears with header 8000 and with 9000; the peripheral files (TERMINAL,
  FLOPPY-1, COSMOS-SPOOLING) show 1 byte.

Not measured here: the 42-byte directory entry, the user-by-number request, the file-information
reply of a read, create, delete, rename, other block sizes, and overwriting a file that exists
(our client has no create, delete or rename operation).

Report from ndinsight on the 64-byte object entry (9 December 2026; their words, NOT checked
here; from their on-disk format notes, checked by them against a real pack, not from the server
code): bytes 60 to 63 are the file pointer, whose top 2 bits are the pointer type (0x40000000 is
indexed, so 400078DA is an indexed file and 000078DA has type 0, both page id 0x78DA); bit 15 of
the first word means "in use" and is the only bit they marked verified, the meaning of the other
bits (our 0x9000 and 0xA000) is open; byte 32 is the main directory index of the last reserving
user, 33 that user's index, 34 the owner's user index, 36 to 37 the current open count, 56 to 59
the bytes in file minus one. Not known to them: whether the server sends the disk entry unchanged
or sets bits while a file is open (which could explain 8000, 9000 and A000 on one file), and the
file-information header (90 vs 93), the device word 0240 and 45F0 vs 45F1.

### 5.6 What RetroIO has for COSMOS (retroio's report, 9 December 2026)

Everything below is retroio's answer from a read of its own code (paths relative to RetroIO's
`src/`). I have NOT checked the file and line citations, except the short-acknowledgement record
(BUGS.md line 121 and `FaClientConversation.cs:298`, which I read). "Tested" means an in-memory
unit test exists; whether a live test passed recently is unverified.

- **Server:** exists, `FaServer` in `RetroIO.Protocols.Xmsg.Servers/src/Fa/FaServer.cs`, name
  `*FA-SERVER`, logical port 4. **Off by default** (`FileServerEnabled` has no default; RetroServer's
  help says "default false"). Tested: reserve, release, open, close, read, write, change file entry,
  and parts of 12 (directory walk, set end of file). Not tested: set block size (the value is only
  stored), create, delete, file information. Operations 1 and 13 are refused as not supported; there
  is no rename. (Its class comment says 4 is refused, but the code serves it.) This corrects the
  line above that says its file server "works" without saying which operations.
- **Client:** exists, `CosmosFileSource` (`Xmsg.Hosting/src/FileSources/CosmosFileSource.cs`): list,
  one entry, read, write, delete; rename, folders and property changes are refused. File information
  is never sent; file facts come from the listing. Live tests only on D100 over HDLC (list, a
  cancelled listing, a cancelled write, write/read/delete, an empty file); none on D102.
- **Ethernet:** `RetroIO.Protocols.Xmsg.Ethernet` (TCP, UDP, loopback and pcap backends) and
  `RetroIO.Protocols.Xmsg.Hub` (hub on TCP 5010, pcap writer); conformance tests replay captures;
  D102 listed our server's files through the hub; the client over Ethernet has never run against a
  machine. Nothing specific to ENNS0/LANCE found, but the search was not deep.
- **Other:** TAD asker (break strategies 2 to 6 and 8 not done), XROUT names, routing across
  machines (in-memory tests only), a sync daemon.
- **Byte after the apostrophe:** thrown away. Read versus write comes from field 3 only (`F2 0003 92
  0001` means write; marked INFERRED). `(PACK:USER)NAME` goes to that user's folder; a pack with
  security refuses a wrong password with 48; an unknown user or pack gets 39.
- **Token:** always a fixed 0x9081 (0x909E was seen in a create capture); the last data message
  carries 0x0001. Their comment says the meaning is unknown.
- **Short acknowledgement counter:** starts at 1, steps (n+1) and 0x7F, so bit 7 is never set;
  RetroIO's BUGS.md says D100's own server went 7E 7F 00 01 in a live listing on 1 December 2026.
  retroio has no raw capture of it (decoded text only), and I have not seen one. Our client and
  server still count as an 8-bit number (C2, S2).
- **Conversation numbers:** start at 0x0042 (inferred), wrap after 0x00FF (a choice, not measured);
  a repeated letter gets the same number; a new Flags 1 from the same port starts a new
  conversation (measured); with all 10 seats taken the connect is only logged and nothing is sent.
- **Resend:** the server never resends by itself (only LAPB T1). A repeated request with the same
  Flags 1 gets the stored reply again without running the operation (tested for the walk only).
  While a write waits for its data, anything a full block long is taken as data with no repeat
  check, so a repeated data message would be written twice; a repeated write request restarts the
  byte count. Both from reading the code; retroio says no test proves either yet and will write
  one (a guess until a test fails).
- **Measured on D100:** 12,690 bytes read and written through their server; error numbers 39, 48,
  73, 70 and 56; D100's own server ends a walk early with `0788 ... 002C`; after RetroIO's restart
  D100 reused an old connection number. Not measured: other block sizes, overwriting a file, an open
  without a reserve, a real server refusing a write-protected pack.

Report from ndinsight on message size (Q5, 9 December 2026; their words, NOT checked here,
partial): in the read and write data path of COS-FA-SERV-E04.PROG the constant 0x0E74 (3700) is the
size of the file entry's data buffer (1850 words at entry+0x11), and one step moves entry[+0x74C]
minus entry[+0x74D], so at most what fits in that buffer. NOT read yet: what the server does when
a request asks for more, and anything about "more than two frames" (the XMSG layer below may split
messages; that program does not show it). No limit is to be coded from this.

More from ndinsight on Q5 (their words, NOT checked here): after the coder routine at 0x29C0 the
server reads a done-count and a status. Status 0: the whole 3700-byte buffer went, the busy flag is
cleared and the offset reset to 0. Status 8: part went, the offset is kept and the next step carries
on from it, so data larger than one message is spread over several steps and is neither refused nor
cut short. Status 9 and any other status are not understood yet, and they have not read what starts
the next step (the client's next request, or the server's own loop). "More than two frames" is still
unanswered.

Report from ndinsight on the 42-byte directory entry (Q3, 9 December 2026; their words, NOT checked
here): they lined up the entry of the listing capture (pack PACK-ONE, D102, 2026-08-04) against the
master block of a real PACK-ONE disk image in their on-disk format notes (directory-label.md, each
field marked verified there). Bytes 10 to 25 are the 16-byte pack name ("PACK-ONE'" and zeros),
26 to 29 the object file pointer (400048FC, indexed, block 18684), 30 to 33 the user file pointer
(400048FE, indexed, block 18686), 34 to 37 the bit file pointer (00004824, contiguous, block 18468),
38 to 41 the unreserved pages (0000347E, 13438; their disk image has 00002CA4, which fits a count
that changes, not validated). The three pointers and the name match their disk byte for byte.
Bytes 0 to 9 (D001 0240 0000 0540 0000) do not match the disk's extended-info block, so they are not
copied from the disk as far as they can see; their meaning is not known (0240 is also the device word
of the file-information reply, so it may be a device or unit number the server adds: a guess). They
have not read the server code that builds the reply or the user-name-by-number reply.

The user-name-by-number reply (one sample, the listing capture): its 16-byte string is "SYSTEM'" and
then 40 00 00 50 41 43 4B 2D 4F. Positions 7 to 15 of the directory entry before it hold the same
nine bytes (I compared the two hex strings myself: equal). So the tail after the apostrophe is what
the earlier reply left in a reused buffer, and the server sends a fixed 16 bytes. ndinsight reads
from this that the bytes after the apostrophe carry no meaning (their inference; one sample, and
that the length is always 16 is not validated, the server code is not read).

More from ndinsight on the entry's head words (their words, NOT checked here, one sample): W3 = 0x0540
(2500 octal) matches the Monitor Calls manual's logical device number "Directory entry number 0,
directory semaphore" (ND-860228.2, p. 614), and our capture asked for directory index 0; W1 = 0x0240
(1100 octal) matches "ECC disk controller 1, data field" in their device-number table; W0, W2 and W4
are not known. They say the file server does not build these bytes (none is a constant in its
program; the kernel's get-directory-entry routine copies all 42 bytes as one block). Matching by
value only. A reply for directory index 1 would settle it (W3 should then be 0x0542). Both my
captures (listing and statistics) ask for index 0 only, so I have none; the server answers index 0
with these bytes as captured.

Report from ndinsight on the kernel side of the directory entry (their words, NOT checked here; read in
the L-VSX-500 carve, segment 006-S3FS): the kernel keeps an in-memory directory table of 24-word
entries (entry n at n x 24 + 130143 octal); the get-entry call returns the first 21 words (42
bytes). So bytes 0 to 9 of the 42 are kernel table words, not disk bytes, and bytes 10 to 41 are
the master-block copy kept in the same entry. W3 = 2500 octal for entry 0 fits a per-entry semaphore
number (directory 2500 + 2n), not validated for n above 0. Reading the table at 130143 octal on a
running machine would settle every head word (needs a machine). For any index above 0 what a real
server sends is not known; our server keeps answering index 0 with the captured bytes.

Report from ndinsight on the file-information header byte, 90 vs 93 (Q2, their words, NOT checked here,
partial): the server program has five routines that write a tag (0x92, 0x94, 0xA2, 0xA4, 0xF2). There
is no word constant 0x0093 in it, so a 93 would have to be built by arithmetic; they have not found
where. The constant 0x0090 appears twice, as a parameter, and whether it is a tag or a count is not
validated. The device word 0240 and 45F0 vs 45F1 are not read yet. Keep replaying the captured bytes
for these fields.

The rest of ndinsight's Q2 report (their words, NOT checked here): byte searches of the server program
find no word 0x0240, no 0x45F0, and 0x45F1 only at odd byte positions, so the server does not carry
these values itself; they most likely reach the reply from what SINTRAN returns for the file (the
copy is not traced). 0x0240 is 1100 octal, the same word as the directory entry's second word and,
in their device list, "ECC disk controller 1" (by value only). What 45F0 vs 45F1 means, and whether
the low bit is set while a file is open, is not read. Replay them as captured until the copy is traced.

The 64-byte string of the file-information reply (ndinsight's reading, checked by me against my two
vectors): it is the file's object entry in its disk layout (ndinsight's layout notes, object-entry.md;
the server fills it with a get-object-entry call, code path not traced). I extracted the entry of
PATCH-FILE from the listing vector (fa_list_d100_d102.h) and from the read vector
(fa_read_d100_d102.h) and compared them. Measured: header word 9000 in the listing, 9303 in the read
(so "90 vs 93" is this word); name and type bytes equal; device word (bytes 30 and 31) 0000, then
0240; current open count (bytes 36 and 37) 0000, then 0001; total open count (bytes 38 and 39) 0001,
then 0002; last read 00000000, then C20812A3; bytes in file minus one 000045F0 in both (so the file
is 0x45F1 = 17905 bytes, and the 45F1 seen in the read reply is that size not reduced by one);
file pointer 400078DA, then 40008F82 (both indexed, different block: not explained). In the whole
listing the other entries show header words 8000, 9000 and A000, device words 0000, 0001, 0002,
0003, 0005, 0200, 0240 and 03D9, and size 0xFFFFFFFF on entries that are not files with data.
ndinsight's names for the other fields (version, access, flags, dates, pages) are their notes'
claims, not checked by me. NOT validated: that opening a file is the only cause of the differences;
the two captures are nine minutes apart with other traffic between them. For our server: the
object entry comes from the file's own state, with the open counts, the device word and the header
bits following our own open state. Plan item: check this on a second file opened and closed under
a capture.

Report from ndinsight on what starts the next data step (Q5, their words, NOT checked here): the
server sends data only while an allowance block in its file entry (4 words at entry+0xB, with a
kind, an amount and a count) still allows it; a request of kind 8 adds or sets the amount and count,
each data step takes the bytes sent off the amount, and while the amount is above 0 the server goes
straight on to the next step. Not validated by them: which wire message grants it, the units, and
what the count is. I read the whole read vector (fa_read_d100_d102.h, a D100 client reading a
17905-byte file from the D102 server) in order. Measured: the client sends 9 read requests (operation
8), each carrying one 4-byte value that counts 0, 1, 2 ... 8; to each the server answers with one
18-byte reply and then two data messages of 1032 bytes (18 data messages in all, the last one also
full length although the file ends inside it); between requests the client sends only short
acknowledgements; then close (operation 6) and release (operation 3). No client message in this
read carries two values that could be an amount and a count. What the 4-byte value means (a number
of 2048-byte steps? a request counter?) is not validated: two data messages of 1024 data bytes
each per request would fit nine requests for 17905 bytes, which is only a count check, not proof.

The 0x64 question, settled by a measurement on ndinsight's private copy of D100 (their report; the
run was mine, 9 December 2026, one listing against the copy's second HDLC line; it ended with no
reply because their debugger breakpoint paused the copy): at the test they had found (0x97A4) the 8
bytes the server tested were 07 E2 00 00 00 02 64 00, message length 12. Those are bytes 22 to 29 of
our connect letter's body: 07E2, 0000, the client word 0002, and 6400. So the 0x64 test is on the
header embedded in the CONNECT LETTER, not on a 07F0 request, the contradiction with our captures is
gone and our body layout is right (their words; I did not see the memory). From the program code, not
measured: a value other than 0x64 at letter byte 28 gets a 078x reply with 0x82 in place of the 07D2
confirm. Our codec (fa_server_is_letter) does not read bytes 28 and 29; all five captured letters
carry 6400 there.

Report from ndinsight on the live dispatch tables of the real server (read from memory on their copy,
after my second listing run paused it at the first incoming message; their words, NOT checked here):
the jump is table base plus the top nibble of header byte 1. Intake table: 07D2 (nibble 13) goes to
9AD4, 07E2 (14) to 9AC8, 07F0 (15) to 9AFE. Header table: 07E2 goes to 97A4 (the 0x64 check of the
connect letter's embedded header) and 07F0 to 982A. The earlier off-by-one was their own labelling.

Where the steps stand (9 December 2026): steps 1 to 4 are done. Step 5: sintranx's adapter in
ndmonlib exists and runs on libxmsg (their report, not checked here); the capture of a real
SINTRAN file server for what the five captures do not show is still to do (BUGS.md S3), and
sintranx has asked for whole raw messages in section 5.5. Step 6, the board, is not started.

## 6. Not known yet

- How the real server behaves when two clients read the same file, or a client disappears
  midway; how long it keeps a seat. A board needs a rule for the second.
- An open client defect that matters here too: C2 (the short-acknowledgement counter past 127),
  in `extras/BUGS.md`.
- Which SINTRAN errors a board should give for its own failures (card removed, card full).

## 7. What RetroIO's server says (the retroio session, 2026-12-07)

Read from RetroIO's code, bug list and history; nothing was run, and none of it is checked here.
Its own warning: most "live on D100" tests test RetroIO's CLIENT against D100's server. That real
SINTRAN used RetroIO's SERVER rests on source comments and commit messages, not on tests.

- **Where:** RetroIO `src/RetroIO.Protocols.Xmsg.Servers/src/Fa/` (FaServer, FaServerSession,
  FaServerStatus, read/write/command drivers); the reply envelope in
  `src/RetroIO.Protocols.Xmsg/src/Fa/FaServerConversation.cs`; storage in
  `src/RetroIO.Protocols.Xmsg.Ndfs/`.
- **Operations it serves:** reserve, release, open, close, read, write, set block size, create,
  delete, the SINTRAN special request (directory walk, file information), change file entry. No
  rename. Its comments disagree on which request codes it refuses.
- **Shown with real SINTRAN, by its comments and commits:** a 12,690-byte file read and written
  from D100; a listing by D100 (and the acknowledgement counter's 7-bit wrap, which matches our
  open client defect C2); change of user captured from D102; rights/password error 48 on D100;
  a repeated request told apart from a new conversation; open refused with error 39.
  **Not shown:** create (served, but COPY-FILE never sends it), delete (only its own client).
- **Its storage interface:** list files, create, delete, open (for writing or not), close, read
  and write at an offset, set length; the caller's identity on every call. Close to sintranx's
  SINTRAN-level table in section 4.2.
- **Not to be copied as fact (its words):** the answer 97 to a write on a read-only pack; what to
  answer a request from a connection made before our restart (D100 then hangs); reserve and walk
  for an unknown user; several status codes not captured; the connection-number limit; listing
  entries built from Windows file facts; D100 sometimes ending a listing early with 002C (cause
  unknown).
- **Captures to use:** RetroIO `src/DOC/captures/FA-READ-WRITE-2026-08-04/` (list, read, write,
  refused open, with decoders), `2026-11-22-fa-two-listings-change-user-d102.pcap`,
  `2026-11-21-xmsg-restart-d102-over-ethernet-hub.pcap`, and `src/DOC/protocols/fa-qform.md`.
- **Live test set-up:** RetroIO's `XmsgNodeLiveD100Tests` puts a node on D100's HDLC line 2 at
  127.0.0.1:10362 (D100 knows it as D19999), skipped unless `RETROIO_RUN_ON_D100` names the test.
  On D100: `COPY-FILE D19999(SYSTEM)."RCLIVE:TXT",(SYSTEM)RCLIVE:TXT`, `LIST-FILES D19999(SYSTEM).`
  D100 is shared with other sessions: ask Ronny before driving it.
