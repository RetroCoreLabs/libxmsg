# libxmsg - known defects

Each entry names the case and its cause. A defect stays here until it is fixed at the root.

## B1 - TAD break strategies 2 to 6, 8, and a mixed strategy 7 table are not implemented

**Where:** `src/libxmsg/tad/tad_asker.c`, `take_break_setting()` and `is_break_char()`.

**What:** the host's BMMX message (TAD opcode 0x04: strategy byte, BRKMAX word, and for
strategy 7 a 16-byte break table) tells the asker which typed character ends a piece of input.
Implemented: 0 (every character), 1 (control characters and DEL, SINTRAN's default), negative
(none), 9 (change BRKMAX only), BRKMAX as the most bytes per letter for strategies 3 and up, and
a strategy 7 table that is all ones (every character) or all zeros (none). For 2 (the MAC
assembler's table), 3 to 6 (system defined), 8 (last user table) and a strategy 7 table with
some bits set, the asker logs an ERROR, counts `stats.unknown_break_strategy`, and cuts input
only at BRKMAX.

**Why it is open:** the character sets of strategies 2 to 6, and the bit order of the 16-byte
table, are not known. The SINTRAN Monitor Calls manual (MON BRKM, InputString) names the
strategies but not their tables. What to do: carve the tables and the bit order from the
SINTRAN TAD code (BDBREA in 20-COS-TAD-POF-CODE.NPL and the terminal driver's break tables), or
capture a host program that sets a mixed table.

**Measured so far (2026-11-10, RetroServer hub and XMSGGW's line, D100):** the command prompt
uses 1; S3-CONFIG's screen sets 7 with BRKMAX 1 and a table of all ones, and after the first
typed byte D100 sets 0.

# libcosmos

## C1 - the character after the apostrophe in a read open is not understood

**Where:** `src/libcosmos/fa/fa_requests.c`, `fa_build_open_read()`.

**What:** a read open names the file as `<spec>'` and one more character. RetroIO's reader sends
`.` (from a capture of `BIGPSH3:TXT'.`) and has read files live with it. The D100 client in
`capture-read.txt` sent `PATCH-FILE:OUT'T`, and in `capture-open-error.txt` `NO-SUCH-FILE:OUT'U`.
libcosmos sends `.`. The unit test allows exactly this byte to differ from the capture and
checks that ours is `.`.

**Seen since (9 December 2026):** a real D100 client sent V on a read in our run, and L, L, C, H on
four tries of one read in sintranx's run; writes came with E or 2 (our run), the capture's W. The
open also carried "(SYSTEM)NAME" with the user in front, and on a listing junk after the first
apostrophe. RetroIO's server ignores the character and takes read or write from field 3 (sintranx's
report, not checked by me). sintranx also reports that its D100's write open of `(SYSTEM)RCLIVE:TXT'E`
carries field 3 = 0001 and its read opens carry no field 3 (their word; I could not find their
file to read the frame). Our server now ends the name at the first apostrophe, tells a write by
field 3, W or the create quotes, and still passes the character to the storage unread.

**Report from ndinsight (9 December 2026; their words, NOT checked here):** in
COS-FA-SERV-E04.PROG a file-name scanner at word address 0x0F19 stops at the first apostrophe and
never reads the byte after it, so that byte may mean nothing to the server (it fits L, L, C, H
on four tries of one read looking like leftover buffer content). They have not traced a caller to
show 0x0F19 is the scanner used for a file-access open, have not ruled out other code reading the
byte, and say where the client gets the byte is a client-side question. The access codes 0 to 9
of SINTRAN's open call (MON 50) do not match these bytes.

**Report from retroio (9 December 2026, NOT checked here):** RetroIO's server throws the byte away
and takes read or write from field 3 only (design document 5.6).

**Why it is open:** what the character means, and whether a server ever looks at it, is not
known. What to do: find where the SINTRAN FA client (COSMOS) builds the open request, or capture
the same file opened twice from two programs.

## C2 - short-ack counter past 127 is not verified

**Where:** `src/libcosmos/fa/fa_client.c`, `enqueue_ack()`.

**What:** the client's short acks count 1, 2, 3, ... in the low byte of the counter field, bit 7
clear. A read of N blocks sends about 3N + 6 of them, so a file over about 80 KB (40 blocks)
reaches 0x80. The captures stop at 0x21. libcosmos counts on as an 8-bit number (as RetroIO's
`FaClientConversation.NextAckCounter` does), so 0x80 and up go out with bit 7 set and the count
wraps from 0xFF to 0x00.

**Measured 9 December 2026** (a raw trace of a listing on a private copy of D100, 226 short acks
of the real server read in order): the real server's count goes `... 7D 7E 7F 00 01 02 ...`, wrapping at
0x7F with bit 7 never set. Our server now does the same (test
`the_short_ack_counter_wraps_at_7f`; it failed first). Our CLIENT counted `7F 80 81 ... E1` over 225
acks in the same run and the real server answered normally, so it tolerates bit 7 set; what a real
CLIENT sends past 127 is still not seen, so the client's counter stays as it is.

**Report from retroio (NOT checked here):** RetroIO changed its client and server to count
7E 7F 00 01 (bit 7 never set) because D100's own server did so in a live listing on 1 December
2026 (their BUGS.md line 121). That is D100's SERVER counter; what a real CLIENT sends past 127
is not reported. retroio has no raw capture of it (decoded text only, logs not kept), so it needs a fresh
capture: a long listing on a private D100 copy.

**Why it is open:** no capture of a transfer that long. What to do: capture a real client
reading a file of 100 KB or more and read the counter of its 128th short ack.

## S1 - the server's conversation numbers, and a full server, are not understood

**Where:** `src/libcosmos/fa/fa_server.c`, `fa_server_letter()`.

**What:** the server numbers its conversations from `first_conversation` up by one, and never
wraps or reuses a number on purpose. When every seat is taken it drops the letter and answers
nothing. Real servers' numbers are small (0004 to 0046 in the captures), and a live D100 ignored
a confirm carrying 0E02 (the xmsg-decode notes, not checked here); what a real server does when
its count grows, and
what it answers when it has no free seat, is not known.

**Report from retroio (NOT checked here):** RetroIO numbers from 0x0042 and wraps after 0x00FF (a
choice); with every seat taken it only logs and sends nothing (its known gap); D100 failed on
0x0E02. Same silence as ours, so this is no measurement of a real server.

**Why it is open:** no capture of a server with many conversations behind it or with every seat
taken. What to do: on nd100x, open more file-access conversations to one SINTRAN than it has
seats, and capture the answers and the numbers.

## S3 - requests the captures do not show are acknowledged and never answered

**Where:** `src/libcosmos/fa/fa_server.c`, `handle_request()`, `handle_special()`, `unsupported()`.

**What:** the server answers only what the five captures show: reserve, release, open (read,
and write with create), close, set block size 2048, read, write, file information, set end of
file, the directory walk, the directory and user names, session finished. Anything else is
acknowledged, counted in `stats.unsupported` and left unanswered, so the client stops and the
count shows why: other operations (create, delete, change file entry, rename; RetroIO serves
some of them, its comments disagree on which), another block size, an open without a reserve,
a second open, and read, write, close or file information with no file open. An open for
writing of a file that exists (no quotes) goes to the storage like any open; what a real server
answers there is not measured either.

**Report from ndinsight (9 December 2026; their words, NOT checked here, partial):** in
COS-FA-SERV-E04.PROG the error number in a reply is passed to a reply builder at 0x369F, which
writes it as F2 0001 A2 <errno>. On the one path they read (0x1C4D) it is 0 on success or a
constant in the code, 0x4142, so the server's errors look like its own 0x41xx constants and not
SINTRAN monitor-call numbers; checked on that path only. 0x4104 ("no file is open on this entry")
was settled from captures, not from code. The numbers for create, delete, rename, change entry,
another block size, an open without a reserve, a second open and a write-open of a file that
exists are NOT known yet; each needs its handler read. They also saw a third token value, 9169.

**More from ndinsight on the error numbers (Q4, their words, NOT checked here):** in one routine of
the server program (Ghidra comments at 0x5380 and 0x5426) the error number is chosen by the file
entry's state, the top 3 bits of entry word 1: state 3 gives 0x4104 ("connected, no file open"; that
meaning rests on 0x4104 being seen on the wire), any other state 0x4102, state 4 goes through a jump
table not read yet; other branches give 0x4117, 0x410D and 0x410C. They have read which constant goes
with which branch, but not what 0x4102, 0x4117, 0x410C, 0x410D or 0x4142 mean, which request reaches
that routine, or what states 0 to 2 and 5 to 7 are. The numbers are tied to branches, not to
operations, so they are not to be mapped to request types yet.

**Why it is open:** a reply that has not been seen from a real server would be a guess. What to
do: capture each from SINTRAN's own file server on nd100x (design step 5), one at a time.

## S5 - the real server goes quiet in the middle of a long listing

**Where:** `src/libcosmos/fa/fa_client.c`, listing with `ND100X_FA_LIST=""` (test_nd100x_fa).

**What (measured 9 December 2026, private copy of D100, four runs, raw traces read frame by frame):**
the listing of all files stops before the end: after 61 and 222 entries (no delay), then 130 and 114
entries (a 40 ms wait before every write; no better). Every time the last
frames are the same: our next request goes out, the machine acknowledges it (its short ack arrives),
and no reply ever follows; after 120 s the client gives up. The machine's console log shows nothing
at that moment. An earlier listing of the real D100 gave all 255 entries.

**Second measurement, same day, fresh private copy, 10 listings, raw traces:** 9 of 10 listed all 255 files
(the request counters ran 00 01 02 ... with no break, 260 requests, wrapping at 7F, so ndinsight's
request-number idea does not fit these runs). Two failed: run 1 (the connect letter got no answer in
30 s) and run 8 (stopped after 19 entries). Run 8 read frame by frame: our counters ran 00 to 15 with no
gap; the server's reply to request 0x15 reached us; we sent our datagram ack and short ack; the server
then sent the SAME frame again four times (the same link sequence number, so it had not seen our
acknowledgement), then sent SABM four times, i.e. the LINK broke, not the file-server conversation. Both
failing runs were the first run after the machine booted or after the count file was deleted; the
success rate when the count file was kept was 2 of 3. Not yet shown: whether our frames to the machine
were lost on the way in (retroio reports the emulated HDLC card dropped whole frames, fixed in RetroCore
commit 266724cf; whether the RetroCore.exe in the D100 folder has that fix is NOT checked).

**Checked after retroio's questions (run 8, 9 December 2026):** four RR frames (N(R)=2) went out to the
machine in answer to its four repeats of the I-frame, so a repeat is answered; the trace file is written
in read order per direction, not by time, so I cannot say each RR followed its repeat. Our T1 expiry
(`on_t1_expiry` in `lapb.c`) already sends the oldest unacknowledged I-frame again, not only a poll. The
four RR and then the SABM from the machine mean the machine did not act on our RR frames; why (lost in
its card, or ignored) is not known.

**Report from retroio, second (NOT checked here):** on their own copy, with milliseconds in their log, a
stall like run 8 was OUR side going quiet: their process logged nothing for 8.4 s, then read the machine's
four repeats of one I-frame and its SABMs inside 2 ms and answered each at once (too late). The copy was
heavily loaded at the time. They did not find why their process paused. My run 8 trace had no times, so I
cannot say whether mine paused too (the trace now carries milliseconds; the next stall can be read).

**Report from retroio (NOT checked here), 9 December 2026:** they have not seen an acked-but-unanswered FA
request and have no capture of one. Their client never repeats a request the server acked and did not
answer, so nobody has tried whether the real server answers a repeat. They did see: D100 ending a walk
itself with `0788 0002 <conn> 8000 002C` (5 of 266 listings), and twice D100 acking the first message and
then sending nothing, but in the XROUT name-table walk before any FA conversation. They are running 40
listings on their own copy (block 20200) and will send any FA silence. The poll point they raised does not
fit our case: in all four stalls every frame of ours was acknowledged, so our link timer was not running.

**Why it is open:** the cause is not known. NOT VALIDATED guesses: the machine copy is slow or busy; a
request the server cannot answer; our request bytes at that entry differ. Next: decode the request
that got no reply (which entry, which bytes) and compare it with the requests that were answered.

## S4 - the server's resending is not tested, and a repeat during a write is not handled

**Where:** `src/libcosmos/fa/fa_server.c`, `fa_server_message()` and `handle_request()`;
`src/libcosmos/fa/fa_server_xmsg.c`, `port_on_error()`, `port_on_peer_restart()`, `port_tick()`
and `port_poll_tx()`.

**What:** the client's short acks are read and ignored: when a reply or data message is lost
above the link, the server waits until the client repeats its request, and then sends the same
answer again. How long a real server waits before it resends, and whether it resends at all above the link,
is not known. **Repeats while the server waits are handled since 9 December 2026** (the server
side of this item): a request sent again while its job is out or while a write waits for its
data gets the ack again and nothing else (no second job, the data already taken stays); a data
message of the block that was already taken gets the ack again and is NOT taken as the block's
other half. Before this a repeated first data message was stored as the second half and the
write ran on the first half twice (found by the new test, as retroio guessed for its own
server). Tests: `a_repeated_first_data_message_is_not_taken_as_the_second_half`,
`a_repeated_write_request_while_waiting_for_data_changes_nothing`,
`a_repeated_second_data_message_does_not_write_again` and
`a_repeated_request_while_the_job_is_out_gets_the_ack_again` in `test_cosmos_server.c`; all four
failed first. What a real server answers to these repeats is NOT measured: the same ack again is
the choice that changes nothing.
Report from retroio (9 December 2026, NOT checked here): RetroIO's server had the same defect, fixed
there with two tests that failed first; it spots a repeat by the datagram's Flags 1, not by the
envelope counter byte, because it measured that D100 resends a datagram unchanged, Flags 1
included. How a real server answers a repeat during a write is not measured by them either.

On a libxmsg node (`src/libcosmos/fa/fa_server_xmsg.c`) the connector sends a frame again
after XENSE, after a peer restart, or when the node has not reported it delivered within
`ack_timeout_ms`. A data message queued for a repeated request is dropped once the seat has
moved on to another request. **The peer-restart path has a test since 9 December 2026**
(`a_peer_restart_mid_transfer_is_survived` in `test_cosmos_loop.c`): the client's node resets
its count in the middle of a read, the connector sends again what was in flight, and the file
comes whole. **The no-acknowledgement path has a test since 9 December 2026**
(`a_late_acknowledgement_makes_the_server_send_again`): everything the client node writes is held
back for longer than the server's `ack_timeout_ms` (set to 40 ms) in the middle of a read, the
resend counter moves from 0 and the file comes whole; with the timeout resend switched off the test
fails. **The XENSE path has a test since 9 December 2026**
(`a_refused_frame_is_sent_again`): our own node never sends XENSE, so the test hands the
refusal to the port the way the node does (as test_tad_asker.c does for the asker); the frame goes
again and the file comes whole, and it fails with that branch broken. The give-up after
`FA_SERVER_XMSG_XENSE_TRIES` refusals of one frame also has a test
(`a_frame_refused_again_and_again_is_given_up`; it fails with the limit removed). Not covered: a
real XENSE datagram arriving through the node.
**The stale data message has a test since 9 December 2026**
(`a_stale_data_message_is_dropped_not_sent`): the loop does not produce the natural cause (an
answer repeated for a repeated request), so the test puts a message for a request the seat is
not on into an idle port's queue and asks the port to send; it is dropped, counted and nothing
goes out, and the test fails with the check broken. The natural cause is still untried. In design step 3 (8 December 2026) frames were lost and doubled on the
in-memory pair both ways, but the link layer (LAPB) put every one back by itself, and the
connector's counters stayed at 0 in every run. A count reset from either node gave the
restart path and no XENSE, so XENSE needs another way to be provoked.

**Why it is open:** the XENSE, timeout and stale-data paths are untried, and what a real server
does is unknown. What to do: a test that makes the server's node refuse a frame with XENSE
(the receiver's count must be behind the sender's without a restart) and one for the stale
data message; and capture
a real server with a client that stops acknowledging.

## T1 - cosmos_loop timed out once on macOS, over TCP, and is not understood

**Where:** `extras/tests/test_cosmos_loop.c`, the first TCP case (`a_file_is_read_whole(true, NULL)`);
GitHub build of commit 6c47e5a, job "macOS clang", 9 December 2026.

**What:** the read gave `result = -6` (XMSG_ETIMEDOUT) and 0 bytes, so the link or the first request
never completed in the time given. The same job passed on the next three pushes (b9d5806, 8453ed0,
5dd4472) with no change to the code under test, and the test passes on Windows and Linux every run.

**Again on 9 December 2026:** the job "macOS clang" of commit 7240962 (a documentation-only change)
failed the same way: `cosmos_loop` result -6, `session_ends` 0, a seat and a port left in use. That is
2 failures in about 8 macOS runs of this test; Windows and Linux have never failed. The repeat step
was skipped on that run because the plain Test step had failed first; it now runs with `if: always()`,
and a timeout prints a `STALL` line with both nodes' state and the server's counts.

**Third and fourth failures, 9 December 2026 (commits b18ab0e and 3d7cc19, macOS only):** the repeat
step ran for the first time and failed on run 6 of 200 (a client timed out with -6 after reading 0 of
7000 bytes; the other time 2048 of 5000). Both failing cases are ones that also run over real loopback
sockets (`a_file_written_reads_back`, `a_file_is_read_whole`); the in-memory variants have no timing and
cannot flake. So the rate on macOS is high, not rare. NOT shown: why. One idea, that the simulated clock
runs while real bytes are late, was tried (2 ms real sleep every 7th step) and did not fail on Windows,
nor did 1,800 runs under 12 parallel loops. The test now prints a `CLIENT n TIMED OUT` line with both
links' counts (frames, retransmissions, T1 timeouts, REJ, duplicates); it has compiled and passed but has
not yet printed on a real failure. Next: read that line from the next macOS failure.

**Read from the macOS log (job of c48889e, 9 December 2026):** `CLIENT 0 TIMED OUT at 10403 ms (tcp)`:
both links DISCONNECTED, client 12 and server 11 T1 timeouts, 18 and 20 retransmissions, 4 duplicates on
the server. That is the link giving up (N2 used up) in simulated time, in the socket variant only. The
test clock moves 1 ms a step; real socket delivery is not tied to it, so on a slow runner bytes written
in one step may not be readable for many steps and T1 (50 ms) runs out. Change made: before each step
the socket variant now waits (real time, at most 2 s) until every byte written has been read, the
same "delivered before the next step" rule the in-memory pair has. Windows passes as before (200 repeats).
NOT yet shown to cure macOS: it stays open until the macOS repeat job passes.

**Why it is open:** the cause is not known. The TCP cases advance a made-up clock one step per
loop while the bytes travel through a real socket, so how late a read arrives on a busy runner
may matter; that is a GUESS, NOT VALIDATED. The macOS job now repeats the whole
loop test 200 times (`Repeat the loop test (T1)` in `build.yml`, since 9 December 2026); it has not
run yet, because GitHub gave no macOS runner on the last push. What to do: read its result; if it
fails, add a log of the step where the run stalls.

# libhdlc (moved in from RetroCoreLabs/libhdlc, 2026-11-10)


### L-PICO - ring_buffer has no lock on the Raspberry Pi Pico

`ring_buffer.h` stops a Pico build with `#error`; `ring_buffer.c` compiles to nothing there, so
the rest of the library still builds.

The Pico uses **`spsc_ring`** instead (Ronny's decision, 2026-11-09): lock-free, exactly one
writer and one reader, safe from an interrupt. It builds for the Cortex-M0+ with no helper
library and with the memory barriers in place (9 `dmb` in the object file, checked with the
Pico SDK's arm-none-eabi-gcc).

Why ring_buffer itself gets no Pico lock: RC422Dev builds FreeRTOS with
`configUSE_MUTEXES = 0`, so the ESP32's FreeRTOS mutex does not exist there, and RC422Dev only
ever has one writer and one reader per ring.

Still open: spsc_ring has run on Windows and Linux with real threads, not yet on a Pico.
RC422Dev is to confirm on the board.
