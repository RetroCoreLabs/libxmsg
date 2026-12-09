# Recipes for client tools

A client tool starts the conversation: it logs in to a SINTRAN machine or asks it for a file. Both
recipes below use [libxmsg](libxmsg.md); the second adds [libcosmos](libcosmos.md). The code is
the shape of programs that exist in this repository, shortened; the full versions are named under
each recipe.

## Every client starts the same way

1. **Pick the transport.** A PC reaches the machine over a TCP stream (nd100x `--hdlc`, or a
   gateway board): [libxmsg_tcp](libxmsg_tcp.md), or your own sockets. A board writes to its
   line through libhdlc.
2. **Fill the ports** (`XmsgPorts`): the transport `write`, and the Flags1 store. The store
   matters: SINTRAN drops a message whose number is behind what it expects, so keep the count
   between runs and use one store for one node number. The live tests keep it in a text file.
3. **Make the node**: `xmsg_node_config_default(&cfg, own_node)`, then `xmsg_node_init()`.
4. **Run the loop** until the work is done:
   `xmsg_node_link_start()` once, then repeat: read bytes, `xmsg_node_feed()`, `xmsg_node_tick()`.
5. **Start the work only when `xmsg_node_is_ready()` says the link is up.**

## Recipe 1: read or list files on SINTRAN

```c
static XmsgNode node;
XmsgNodeConfig cfg;
XmsgPorts ports;
XmsgNodeCallbacks cb;

xmsg_node_config_default(&cfg, own);          /* our node number */
memset(&ports, 0, sizeof ports);
ports.transport.write = line_write;           /* sends the bytes to the TCP stream */
ports.flags1.ctx = &store;                    /* the message count, kept between runs */
ports.flags1.load = store_load;
ports.flags1.save = store_save;
memset(&cb, 0, sizeof cb);
xmsg_node_init(&node, &cfg, &ports, &cb);

static FaClient client;
FaClientCallbacks fcb = {&got, on_opened, on_data, on_done, on_directory, on_entry, NULL};
fa_client_init(&client, NULL, &fcb);          /* NULL: the default settings */

xmsg_node_link_start(&node, now);
while (!got.done) {
    now = clock_ms();
    n = tcp_read(sock, chunk, sizeof chunk);  /* never blocks */
    if (n < 0) break;                         /* the line closed */
    if (n > 0) xmsg_node_feed(&node, chunk, (size_t)n, now);
    xmsg_node_tick(&node, now);
    if (!started && xmsg_node_is_ready(&node)) {
        /* peer = the machine's node number, peer_system = its system number */
        fa_client_read(&client, &node, peer, peer_system, user, user, password, file, now);
        started = true;                       /* or fa_client_list(..., filter, now) */
    }
}
```

`file` is `"NAME:TYPE"` in `remote_user`'s directory. The callbacks give you the result:
`opened(length)`, then `data(offset, bytes, n)` in order (the padding of the last block is cut),
then `done(result, sintran_error)`. A listing calls `directory()` once and `entry()` for each
file. A filter of `""` lists everything and `"NAME:TYPE"` matches one. `fa_client_cancel()` stops
a transfer early and gives the server's seat back.

Full program: `extras/tests/integration/test_nd100x_fa.c`.

## Recipe 2: write a file to SINTRAN

The same set-up, then:

```c
fa_client_write(&client, &node, peer, peer_system, user, user, password,
                "NAME:TYPE", length, FA_WRITE_CREATE, now);
```

The bytes come through the `source(ctx, offset, out, n)` callback, which may be asked for the same
range twice (a frame sent again), so keep them until `done`. `FA_WRITE_CREATE` makes a new file
and a file that exists is refused with error 62. `FA_WRITE_OVERWRITE` replaces one. A program
that does not know which, creates and overwrites on 62. The length must be at least 1.

## Recipe 3: a terminal session on SINTRAN

The `tad` asker opens a CONNECT-TO session to a terminal on SINTRAN. The ready-made tool is
[`examples/host_tad_telnet`](../../../examples/host_tad_telnet/README.md): each telnet client gets
its own session on the machine, over an HDLC-over-TCP link. It has its own socket code and does
not use `xmsg::tcp`. How to run it: [Quick start](../../../README.md#quick-start).

## Where to look next

- [libxmsg](libxmsg.md) for the node, [libcosmos](libcosmos.md) for the file client.
- The header of each call (`fa_client.h`) has the exact arguments and results.
- [Server recipes](server-recipes.md) for the other side.
