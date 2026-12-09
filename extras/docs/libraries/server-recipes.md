# Recipes for server tools

A server tool waits for the SINTRAN machine to come to it. This page shows the file server, which
is the one built here: SINTRAN's `COPY-FILE` and `LIST-FILES` name a file on your system, and
your program answers.

## What your program supplies

- **A libxmsg node** with an `on_letter` callback. The node tells you about every letter that
  arrives on port 0; the file server takes the ones for `*FA-SERVER`.
- **Seats**: one `FaServerSeat` per conversation at the same time. Each holds one 2048-byte block.
- **Ports**: a few more `FaServerXmsgPort` than seats, because a seat is freed when the client
  says session finished while the server's close is still on its way.
- **Storage**: one function, `run(ctx, job)`. The server opens no files and decides no access
  rights; you do both inside that function.

## The shape of the program

```c
static FaServerSeat   seats[MAX_SEATS];
static FaServerXmsgPort ports[MAX_PORTS];     /* MAX_PORTS = MAX_SEATS plus a few */
static FaServerXmsg   srv;

static void on_letter(void *ctx, const XmsgDatagram *dg, uint32_t now_ms)
{
    fa_server_xmsg_offer(&srv, dg, now_ms);   /* 1 = it was for *FA-SERVER */
}

/* ... make the node with cb.on_letter = on_letter ... */

FaServerXmsgConfig sc;
memset(&sc, 0, sizeof sc);
sc.server.seats = seats;
sc.server.seat_count = MAX_SEATS;
sc.server.storage.run = store_run;
sc.server.first_conversation = 0x0042u;
sc.server.token = 0x90BBu;
sc.ports = ports;
sc.port_count = MAX_PORTS;
fa_server_xmsg_init(&srv, &node, &sc);
```

Then run the node loop as in the [client recipes](client-recipes.md): feed bytes, tick, and the
server does the rest.

## Your storage function

The server calls `run(ctx, job)` once per request. `job->kind` says what to do:

| Kind | What you do |
|---|---|
| `FA_JOB_CHECK_USER` | May this user, with this password word, use the server? |
| `FA_JOB_OPEN` | Open `job->name` (for `job->user`); set the length and file number. `job->create` means create it. |
| `FA_JOB_FILE_INFO` | Give the open file's 64-byte object entry. |
| `FA_JOB_READ` / `FA_JOB_WRITE` | Fill, or take, block `job->value` through `job->block`. Pad the end of the last read block with zeros. |
| `FA_JOB_SET_END` | Set the open file's length to `job->value` bytes. |
| `FA_JOB_CLOSE`, `FA_JOB_RELEASE`, `FA_JOB_SESSION_END` | Close the file; the client releases; the conversation ended. |
| `FA_JOB_NEXT_ENTRY`, `FA_JOB_DIRECTORY`, `FA_JOB_USER` | The next file matching `job->name`; a directory entry; a user's name. These make a listing. |

Set `job->error` to 0, or to a SINTRAN error number, which goes to the client unchanged. Return
`FA_STORAGE_DONE` when the results are filled in. If the answer will take a while (an SD card on
a board), return `FA_STORAGE_PENDING` and call `fa_server_xmsg_job_done(&srv, job)` later; the
server keeps one job per conversation and waits.

A password arrives as the folded 16-bit word. The fold is `sintran_password_fold()` in
`libcosmos/sintran/sintran_password.h`; fold the stored password the same way and compare words.

## A different carrier

Without a libxmsg node, use `fa_server.h` directly: call `fa_server_letter()` for the connect
letter and `fa_server_message()` for every later message body, and give the server a `deliver`
function that sends a body to the client. ndmonlib's network side does this on its own XMSG ports.

## Where to look next

- The proof, step by step, and the measured details of a real server's answers:
  [file server design](../cosmos/file-server-design.md).
- A complete working server and a slow-storage variant: `extras/tests/test_cosmos_loop.c`; the
  storage it uses is in `extras/tests/fa_test_store.h`.
- [libcosmos](libcosmos.md) and the header `fa_server.h`.
