# Plan: the XMSG kernel layer inside libxmsg

**Next:** Ronny reads this plan. No code is written until he has, and not before the gate in section 4.

Source: the plan in the nd-lang repository (`docs/plan-xmsg-library.md`, section 3 and 4, written by
another session). Everything below that I did not read in code myself is marked NOT VALIDATED.

## 1. What it is, in plain words

Today the "kernel" of XMSG (the part that owns ports, message buffers, the random port numbers and the
table of server names) exists in four places: ndmonlib (C, inside the SINTRAN emulation), RetroIO (C#),
the ND-500 emulator's NDIX stand-in, and nd-lang's host message server. libxmsg itself only has the
wire side: framing, LAPB, the node, and a name and route table of its own.

The decision (Ronny, 10 December 2026, as asked in this session): the kernel goes into libxmsg as a
NEW FOLDER, owned by this session, so there is one copy in C. libxmsg then has two layers:

- the **kernel folder** (new): ports, messages, queues, XROUT names, letters, seats. It knows nothing
  of SINTRAN memory, registers, threads or sockets. It never waits; it hands "a task should wake" and
  "send this datagram" back to its user through a small table of functions.
- the **wire side** (what exists): the node, datagrams, Flags1, LAPB, HDLC framing, the TCP link, COSMOS.

## 2. What this session does (and does not)

Does: add the folder, bring the kernel code and its tests in from ndmonlib unchanged in behaviour,
connect the node to it, keep the tests green and the CI as it is (all seven jobs).

Does not: touch ndmonlib, the ND-500 emulator, nd-lang or sintranx. Each of those owners changes
their own side; this session answers with the measurement and the test.

## 3. The work, in order (this repository's part)

| # | Change | Test that proves it |
|---|---|---|
| 3a | A new folder `src/libxmsg/kernel/` with the kernel files from ndmonlib (ports, buffers, XROUT), renamed with a `xk_` prefix, no SINTRAN includes | the three ndmonlib kernel test files, moved here with the same checks, pass; the library builds with the compile flags of the house standard |
| 3b | The datagram joint: the node hands each datagram to the kernel and the kernel hands datagrams out through the table | a loop test in the style of `test_cosmos_loop.c`: two nodes, two kernels, a message sent and answered over the in-memory line and over the socket line |
| 3c | One owner for names: today the node keeps its own XROUT name and route tables and ndmonlib's kernel keeps another. The kernel keeps the table and the node asks it | the existing XROUT, TAD and COSMOS tests give the same result as before the change |
| 3d | Docs: the library docs page for the kernel folder (the picture and the use) | the docs check and the site build pass |

## 4. When

NOT VALIDATED, relayed from the sintranx session through nd-lang: XMSG code only moves after the
chat runs end to end on sintranx; until then new code stays in ndmonlib, written so it can be lifted
out (their steps 0 to 2). So this plan waits for two things: ndmonlib having put its SINTRAN
reach-ins behind the table of functions (their steps 1 and 2), and Ronny's go for step 3.

## 5. Things I need before step 3a

1. The ndmonlib commit to copy from (its libxmsg pin is 25 commits behind this repository).
2. Whether RetroIO's C# kernel and the ndmonlib C kernel agree. nd-lang's plan says RetroIO is the
   one to align with and real SINTRAN on lane 2 decides a difference. Who runs lane 2 for a check?
3. The size limits to build in: the node today is built with fixed sizes (ports, sessions, buffers);
   a kernel for a PC and one for a small board need different ones. Proposed: the same compile-time
   sizes the node already has (`XMSG_MAX_SESSIONS` and friends), no heap.

Answers from nd-lang, 10 December 2026 (relayed, NOT checked here):

1. The ndmonlib commit to copy from does not exist yet. It is the commit where the sintranx session
   finishes steps 1 and 2; its hash comes from that session when it reports. Not the old pin.
2. The real-SINTRAN check (lane 2) is run by nd-lang, by hand, never on scheduled CI. This session
   sends the cases (what each kernel does differently) and nd-lang measures them.
3. Agreed: the kernel keeps the name table and the node asks it.

## 6. Risks

- The node and the kernel both have a name table today; merging them (3c) can change which name wins.
  The tests must pin the old answer first.
- The file server and terminal code in libxmsg use the node's names today; they must keep working on
  every step. Nothing is switched off, only moved.
- Size: nd-lang counts about 3,050 lines of kernel in ndmonlib. That is large next to this library's
  wire side; the folder has its own CMake option so a small board can leave it out.
