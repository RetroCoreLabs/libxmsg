# Protocol registry (vendored)

A copy of the XMSG protocol registry; its source and commit are in [`UPSTREAM.txt`](UPSTREAM.txt). **Do not edit the registry files here.**

| File | What it does |
|---|---|
| [`catalog.json`](catalog.json) | The list of protocols. |
| [`sintran-wire.json`](sintran-wire.json), [`tad-wire.json`](tad-wire.json), [`fa-qform.json`](fa-qform.json), [`xrout-services.json`](xrout-services.json), [`chat-wire.json`](chat-wire.json) | One registry per protocol. |
| [`generate_c.py`](generate_c.py) | Writes the C headers. |

[Back to the repository README](../../README.md)
