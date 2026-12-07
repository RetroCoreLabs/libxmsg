# libcosmos

COSMOS file access over XMSG. **Client only**: read, write and list files on a SINTRAN machine. There is no file server yet. Built with `-DXMSG_WITH_COSMOS=ON`; depends on [libxmsg](../libxmsg/README.md). Open defects C1 to C3 are in [BUGS.md](../../extras/BUGS.md).

| Folder | What is in it |
|---|---|
| [`fa/`](fa/README.md) | The file-access client and its messages. |
| [`qform/`](qform/README.md) | The tagged value format inside the messages. |
| [`sintran/`](sintran/README.md) | SINTRAN password scrambling. |

[Back to the repository README](../../README.md)
