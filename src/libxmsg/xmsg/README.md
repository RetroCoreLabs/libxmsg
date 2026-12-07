# XMSG datagrams and node

Messages, and the node that carries sessions over one link.

| File | What it does |
|---|---|
| [`xmsg_node.h`](xmsg_node.h), [`xmsg_node.c`](xmsg_node.c) | One node: a link to a peer machine and the sessions over it. |
| [`xmsg_session.h`](xmsg_session.h) | What each protocol on top of the node implements. |
| [`xmsg_dg.h`](xmsg_dg.h), [`xmsg_dg.c`](xmsg_dg.c) | One datagram: parse and build. |
| [`xmsg_subhdr.h`](xmsg_subhdr.h), [`xmsg_subhdr.c`](xmsg_subhdr.c) | The 14-byte sub-header of a data frame. |
| [`xmsg_flags1.h`](xmsg_flags1.h), [`xmsg_flags1.c`](xmsg_flags1.c) | The outgoing datagram number per peer machine. |
| [`xmsg_frag.h`](xmsg_frag.h), [`xmsg_frag.c`](xmsg_frag.c) | Joining a message that arrived in two parts. |
| [`xmsg_portword.h`](xmsg_portword.h), [`xmsg_portword.c`](xmsg_portword.c) | The port words sessions are addressed by. |

[Back to the repository README](../../../README.md)
