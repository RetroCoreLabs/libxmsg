# Plan: fix the open defects

**Next:** a real repeated request for the stale data path; and read the result of the macOS repeat
job for T1 once GitHub gives a macOS runner. Both can be done here, with no machine and no other
session.

Every defect is described in [BUGS.md](BUGS.md). This file holds only the work that fixes them,
and an item is deleted when its defect is gone from BUGS.md.

## 1. Can be done here, now

| Defect | Fix | Proof |
|---|---|---|
| S4: the stale data path runs only with a message put in by the test; a real XENSE datagram through the node is untried | The restart path now has a test. A count reset from either node gives the restart path and no XENSE, so find a way to put the receiver's count behind the sender's without a restart; then the stale message. | The connector's resend counters move from 0, and the transfer still ends with the right bytes. |
| T1: cosmos_loop timed out once on macOS over TCP | The CI job now repeats the test 200 times. Read its result; if it fails, log the step where it stalls and fix the cause. | The repeated job passes every time. |
| C2 and S2: counter past 127 | retroio reports D100's server counts 7E 7F 00 01, but has no raw capture (only its decoded text; the live logs were not kept). Needs a fresh capture: a long listing on a private D100 copy (7 acks per 4 entries step, so a long listing wraps), read frame by frame. If it shows the wrap at 0x7F, change the server counter with a test first; the client's counter stays open until a real client's acks past 127 are seen. | The capture's frames, read in order. |
| B1: strategy 7 table bit order | Nothing to code until the order is known (see 2). | |

## 2. Needs a machine (a private copy of D100 on nd100x)

| Defect | What to run |
|---|---|
| C1: what the character after the apostrophe means | Open the same file from two programs on D100 and read both opens. sintranx has reported characters L and C and H; their frame has not been read here. |
| C2 and S2: short-ack counter past 127 | Capture a real client reading 100 KB or more, and a real server answering one; read the 128th short ack. |
| S1: a full server, conversation numbers | Open more file-access conversations to one SINTRAN than it has seats; capture the answers and the numbers. |
| S3: requests the captures do not show | Capture each from SINTRAN's own file server, one at a time: create, delete, change file entry, rename, another block size, a second open, an open without reserve, overwrite. Then answer them, nothing before. |
| Connect letter with another value at bytes 28-29 | ndinsight read in the program that a letter whose byte 28 is not 0x64 gets a 078x reply with 0x82, not the confirm. Send such a letter to a real server and read the answer; then decide whether our server must refuse it the same way. | The reply frame, read in order. |
| Directory entry head words | Ask a real SINTRAN server for directory index 1 (and 2) and read W3: ndinsight expects 0x0542 if W3 is the directory entry's device number. Our client has no call for another index. | The reply frames, read in order. |
| Section 5.5 of the design | Whole raw messages for the directory entries, as sintranx asked. |

## 3. Needs ndinsight (carving)

| Defect | What to carve |
|---|---|
| B1: break strategies 2 to 6, 8, the 16-byte table | The tables and bit order from BDBREA in the SINTRAN TAD code. |
| C1, S1, S3 | Where the SINTRAN file-access client builds the open request, and the server's error replies. Asked on 9 December 2026; no answer yet. |

Reports received (ndinsight, 9 December 2026; their words, not checked here): the reply token word
(9081 / 90BB) is never stored by the server program, so it may be stack leftovers with no meaning.
They have not read every instruction and say a live read of the stack would settle it. Until then
`fa_server.h` keeps saying the token is chosen by the program. Their questions 2 to 6 are still to come.

## 4. Needs the Pico

L-PICO: RC422Dev confirms `spsc_ring` on the board.

## 5. Not defects, but still open

- Step 6 of the file server: the board version (XMSGGW).
- The library documentation: pushed in commit b9d5806; the live pages and logo to be fetched.
