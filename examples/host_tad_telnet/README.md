# host_tad_telnet

Gives each telnet client its own terminal session on a SINTRAN machine, over an HDLC-over-TCP link. It has its own socket code and does not use `xmsg::tcp`.

| File | What it does |
|---|---|
| [`host_tad_telnet.c`](host_tad_telnet.c) | The program. |
| [`CMakeLists.txt`](CMakeLists.txt) | Its build; on Windows it is linked so that it needs no extra DLLs. |

## Running it

To telnet to a SINTRAN machine, start nd100x with `--hdlc=1:1362`, define a link there for node
19999, and run the tool. Then `telnet localhost 2300`:

```mermaid
flowchart LR
    T["Telnet client"] -->|"TCP port 2300"| H["host_tad_telnet<br/>node 19999"]
    H -->|"HDLC frames over TCP port 1362"| E["nd100x running SINTRAN III<br/>node 100, system D100"]

    classDef app  fill:#2196F3,stroke:#1565C0,stroke-width:2px,color:#fff
    classDef core fill:#009688,stroke:#00695C,stroke-width:2px,color:#fff
    classDef ext  fill:#E91E63,stroke:#AD1457,stroke-width:2px,color:#fff

    class T app
    class H core
    class E ext
```

```bash
build/examples/host_tad_telnet/host_tad_telnet --hdlc 127.0.0.1:1362 --node 19999 \
    --peer 100 --system D100 --listen 2300
```

The tool has two modes, chosen with `--mode`:

| Mode | What a telnet client gets | When SINTRAN logs out |
|---|---|---|
| `direct` (default) | a TAD session on `--system` at once | the session is hung up and the telnet connection closed |
| `prompt` | `login:` / `password:`, then the tool's `TAD>` command line | the session is hung up and the user is back at `TAD>` |

At `TAD>`: `CONNECT <system>` (for example `CONNECT D102`), `LIST` (the routing table of the host we are linked to), `NAMES`
(the system names and named ports the host knows, as LIST-NAMES shows them), `WHO`
(the clients on the tool), `INFO` (the link: nodes, state, counters, uptime), `HELP`, and
`EXIT`/`LOGOUT`/`QUIT`, and `PASSWORD` (change your own password: old, new, again). Admins also have
`USERS` (the users, level and change flag), `ADDUSER name [admin]` (asks the password twice; the new
user must change it at the first login), `DELUSER name` (never the last admin) and `RESETPW name`
(a new password, asked twice, that the user must change at the next login); other users get
"not allowed". In both modes a dropped telnet connection hangs the TAD session up at once.

In prompt mode a telnet user moves between these states:

```mermaid
stateDiagram-v2
    [*] --> Login: telnet connects
    Login --> Login: wrong password (a short wait)
    Login --> [*]: the tries are used up
    Login --> NewPassword: logged in, must change
    NewPassword --> Prompt: new password typed twice
    Login --> Prompt: logged in
    Prompt --> Session: CONNECT system
    Session --> Prompt: SINTRAN LOGOUT, or the session ends
    Prompt --> [*]: EXIT, LOGOUT or QUIT
    Session --> [*]: telnet dropped (the session is hung up)
    Prompt: TAD> command line
    Session: TAD session on the SINTRAN machine
    NewPassword: forced new password
```

Each user has a level: **admin** (may add and delete users, reset any password, change settings)
or **user** (may use ND sessions and change their own password). A user marked "must change" is
asked for a new password twice right after the login, and the users file is written before `TAD>`
shows; an empty password, the old password again, or two entries that differ are refused.

## Switches

| Switch | Default | Meaning |
|---|---|---|
| `--users FILE` | `host_tad_telnet.users` | the users for prompt mode; when the file is missing or holds no user, prompt mode creates it with the default admin (name `admin`, password `admin`, must change) and prints a warning |
| `--esc-ms N` | 50 | an ESC with no other byte within N ms is the escape key (the host breaks the running program); 0 = ESC is always text |
| `--term-type N` | 0 | the terminal type sent to the host, decimal |
| `--user NAME` | `TELNET` | the user name TADA shows for the session, at most 16 characters |
| `--raw-keys` | off | typed bytes go without the parity bit |

## The users file

Users are kept with a PBKDF2-HMAC-SHA256 hash (random 16-byte salt, 100000 iterations), one line
each: `name:pbkdf2-sha256:<iterations>:<salt hex>:<hash hex>:<flags>`, where `<flags>` is `admin`
or `user`, optionally followed by `,change` (for example `admin,change`: must set a new password at
the next login). A line without the flags field, from an older file, reads as `user` with no change
needed; the tool always writes all six fields. Lines starting with `#` are comments. Manage them
without a running tool:

```bash
host_tad_telnet --add-user NAME [--admin] [--users FILE]  # asks the password twice, echo off; level user unless --admin
host_tad_telnet --del-user NAME [--users FILE]            # refuses to delete the last admin
host_tad_telnet --list-users [--users FILE]               # name, level, and "must change password"
host_tad_telnet --reset-password NAME [--users FILE]      # new password twice; must change at next login
```

The password hash runs through a replaceable function (`auth_hash_set_port()` in
`src/libxmsg/auth/auth_hash.h`), so a board can use a faster implementation, such as mbedTLS on
the ESP32 SHA hardware; without one the library's own PBKDF2 is used. The header describes how.

[Back to the repository README](../../README.md)
