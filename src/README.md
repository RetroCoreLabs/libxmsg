# Source: the libraries

Everything a program compiles. The Arduino IDE builds every `.c` file under this folder.

| Folder | What is in it |
|---|---|
| [`libhdlc/`](libhdlc/README.md) | Frames on a line. Can be used on its own (`hdlc::hdlc`). |
| [`libxmsg/`](libxmsg/README.md) | The link, XMSG messages, name lookup, terminal sessions, console (`xmsg::xmsg`). |
| [`libcosmos/`](libcosmos/README.md) | COSMOS file access: client and server (`cosmos::client`, `cosmos::server`, `cosmos::server_xmsg`, off by default). |
| [`libxmsg_tcp/`](libxmsg_tcp/README.md) | Optional TCP connection for PC programs (`xmsg::tcp`). |
| [`cmake/`](cmake/README.md) | Compiler settings shared by the targets. |

| File | What it does |
|---|---|
| [`CMakeLists.txt`](CMakeLists.txt) | The build: targets and options. |
| [`libhdlc.h`](libhdlc.h), [`libxmsg.h`](libxmsg.h) | Top-level headers so the Arduino IDE finds the library. |

[Back to the repository README](../README.md)
