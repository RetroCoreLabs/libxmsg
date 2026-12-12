# Tests

Unit tests, one program per area, run with `ctest --test-dir build`. Build with `-DXMSG_WITH_COSMOS=ON` to include the file access test.

| Folder | What is in it |
|---|---|
| [`libhdlc/`](libhdlc/README.md) | Tests of libhdlc. |
| [`integration/`](integration/README.md) | Tests against a running SINTRAN machine. |
| [`pair/`](pair/README.md) | Two endpoints that talk to each other. |
| [`vectors/`](vectors/README.md) | Captured traffic. |

| Test | What it checks |
|---|---|
| [`test_smoke.c`](test_smoke.c) | Headers stand alone; generated accessors read a captured frame. |
| [`test_log.c`](test_log.c) | Levels, categories, long lines. |
| [`test_lapb.c`](test_lapb.c), [`test_pair_lapb.c`](test_pair_lapb.c) | The link, alone and between two stations with a faulty wire. |
| [`test_pair_hdlc.c`](test_pair_hdlc.c) | Two framers in memory and over TCP. |
| [`test_sintran_hdr.c`](test_sintran_hdr.c), [`test_xmsg_dg.c`](test_xmsg_dg.c), [`test_xmsg_flags1.c`](test_xmsg_flags1.c), [`test_xmsg_frag.c`](test_xmsg_frag.c) | Header, datagrams, numbering, split messages. |
| [`test_pair_node.c`](test_pair_node.c) | Two nodes talking. |
| [`test_xrout_route.c`](test_xrout_route.c), [`test_xrout_name.c`](test_xrout_name.c), [`test_pair_route.c`](test_pair_route.c), [`test_pair_names.c`](test_pair_names.c) | Routing and name questions. |
| [`test_tad_asker.c`](test_tad_asker.c), [`test_tad_responder.c`](test_tad_responder.c) | Terminal sessions replayed against captures. |
| [`test_term.c`](test_term.c), [`test_auth.c`](test_auth.c), [`test_console.c`](test_console.c), [`test_console_tad.c`](test_console_tad.c) | Command line, users and login. |
| [`test_tcp.c`](test_tcp.c) | Two nodes over `xmsg::tcp`. |
| [`test_cosmos_fa.c`](test_cosmos_fa.c) | The file client replayed against captured server messages. |
| [`test_cosmos_server.c`](test_cosmos_server.c) | The file server fed the captured client messages; it must send the real server's messages. Linked without libxmsg. |
| [`test_cosmos_loop.c`](test_cosmos_loop.c) | Our file client against our file server on two libxmsg nodes: read, write, listing, refusals, several conversations, slow storage, lost frames; in memory and over loopback TCP. |
| [`test_util.h`](test_util.h) | The test helpers. |
| [`fa_test_store.h`](fa_test_store.h) | A small file store in memory, the program's side of the file server in the tests. |
| [`CMakeLists.txt`](CMakeLists.txt) | Registers the tests. |

[Back to the repository README](../../README.md)
