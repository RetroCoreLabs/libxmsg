# libcosmos

COSMOS file access over XMSG: a client that reads, writes and lists files on a SINTRAN machine, and a file server (`*FA-SERVER`) that SINTRAN can read files from. Three libraries, so a program takes only what it needs:

| CMake target | What it holds | Needs | Switch |
|---|---|---|---|
| `cosmos::common` | QFORM, the password fold, the message layouts, text forms | nothing | on with either side |
| `cosmos::client` | the client ([`fa/fa_client.h`](fa/fa_client.h)) | common, [libxmsg](../libxmsg/README.md) | `-DXMSG_WITH_COSMOS_CLIENT=ON` |
| `cosmos::server` | the server ([`fa/fa_server.h`](fa/fa_server.h)), with no carrier | common | `-DXMSG_WITH_COSMOS_SERVER=ON` |
| `cosmos::server_xmsg` | the server on a libxmsg node ([`fa/fa_server_xmsg.h`](fa/fa_server_xmsg.h)) | server, [libxmsg](../libxmsg/README.md) | on with the server |

`-DXMSG_WITH_COSMOS=ON` switches both on, and `cosmos::cosmos` links everything that is on. The server's design and how it is proven: [extras/docs/cosmos/file-server-design.md](../../extras/docs/cosmos/file-server-design.md). Open defects C1 to C3 and S1 to S4 are in [BUGS.md](../../extras/BUGS.md).

| Folder | What is in it |
|---|---|
| [`fa/`](fa/README.md) | The file-access client, the server and their messages. |
| [`qform/`](qform/README.md) | The tagged value format inside the messages. |
| [`sintran/`](sintran/README.md) | SINTRAN password scrambling. |

[Back to the repository README](../../README.md)
