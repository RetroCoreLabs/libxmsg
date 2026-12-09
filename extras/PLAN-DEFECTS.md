# Plan: fix the open defects

**Next:** C3 (write fails, file stays open) and the two S4 tests. Both can be done and proven
here, with no machine and no other session.

Every defect is described in [BUGS.md](BUGS.md). This file holds only the work that fixes them,
and an item is deleted when its defect is gone from BUGS.md.

## 1. Can be done here, now

| Defect | Fix | Proof |
|---|---|---|
| C3: a write whose `source` fails leaves the file open | Ask `source` for both 1024-byte halves of a block before the block's write request goes out, so a failure is found while nothing is announced and the normal teardown (close, release, session finished) runs. | A loop test where `source` fails on the second half of a block: the server ends with no file open and its seat free. Must fail before the fix. |
| S4: resend paths never run | Write the two tests BUGS.md names: the client node restarts its count (a reachability request) while a reply is in flight; a frame is refused with XENSE. | The connector's resend counters move from 0, and the transfer still ends with the right bytes. |
| S4: a request repeated while the server waits for a write's two data messages, or while a slow job is out, is dropped | Decide what a repeat means in those two states and handle it, once the tests above show the real behaviour. | A loop test per state. |
| B1: strategy 7 table bit order | Nothing to code until the order is known (see 2). | |

## 2. Needs a machine (a private copy of D100 on nd100x)

| Defect | What to run |
|---|---|
| C1: what the character after the apostrophe means | Open the same file from two programs on D100 and read both opens. sintranx has reported characters L and C and H; their frame has not been read here. |
| C2 and S2: short-ack counter past 127 | Capture a real client reading 100 KB or more, and a real server answering one; read the 128th short ack. |
| S1: a full server, conversation numbers | Open more file-access conversations to one SINTRAN than it has seats; capture the answers and the numbers. |
| S3: requests the captures do not show | Capture each from SINTRAN's own file server, one at a time: create, delete, change file entry, rename, another block size, a second open, an open without reserve, overwrite. Then answer them, nothing before. |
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
