# Users and login

Used by the console of a gateway. No outside crypto library is needed.

| File | What it does |
|---|---|
| [`auth_hash.h`](auth_hash.h), [`auth_hash.c`](auth_hash.c) | SHA-256, HMAC and PBKDF2. |
| [`auth_user.h`](auth_user.h), [`auth_user.c`](auth_user.c) | User records with password hashes, and the check. |
| [`auth_login.h`](auth_login.h), [`auth_login.c`](auth_login.c) | The login dialogue. |

[Back to the repository README](../../../README.md)
