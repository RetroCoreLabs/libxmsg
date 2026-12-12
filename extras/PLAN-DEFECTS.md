# Plan: fix the open defects

**Next:** one capture round on a private D100 copy for C1, S1, S3 and S5 (see the table; S5 also waits for retroio's 40-listing run).

Every defect is described in [BUGS.md](BUGS.md). This file holds only the work that fixes them,
and an item is deleted when its defect is gone from BUGS.md.

## 1. Can be done here, now

| Defect | Fix | Proof |
|---|---|---|
| S4: the stale data path runs only with a message put in by the test | Our client repeats a request only after a XENSE or a peer restart, and a restart at any of the first 9 frames leaves no stale message (measured). So the natural cause needs something else: a client of another kind, or a real machine that repeats a request. | The connector's stale counter moves, and the transfer still ends with the right bytes. |
| C2: client counter past 127 | S2 is done: the real server's count wraps 7E 7F 00 01 (raw trace, 9 December 2026) and ours now does the same. Left: what a real CLIENT sends past 127, which needs a real client (another session's) reading 100 KB or more on a private D100 copy. Our client counter stays as it is until then. |
| B1: strategy 7 table bit order | Nothing to code until the order is known (see 2). | |

## 2. Needs a machine (a private copy of D100 on nd100x)

| Defect | What to run |
|---|---|
| C1: what the character after the apostrophe means | Open the same file from two programs on D100 and read both opens. sintranx has reported characters L and C and H; their frame has not been read here. |
| C2: client short-ack counter past 127 | Capture a real client reading 100 KB or more; read its 128th short ack. |
| S5: a long listing stops in the middle (the connect-time failure is fixed) | Read retroio's 40-listing results. Then run listings on a private copy, at least 45 s after the console shows START COSMOS BASIC MODULE, with `ND100X_TRACE_FILE` set, until one stalls; read that trace by time (ms) with `trace_decode.py`. 10 of 10 passed on 12 December. | A stall trace read frame by frame. |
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
