# DTLS OpenSSL interoperability scripts

These scripts reproduce the OpenSSL DTLS 1.2 interop matrix used during development.

- `gen_dtls_certs.py`: generates the ECDSA / client certificate fixtures into `tests/resource/crypto/ecc-dtls/`.
- `run_interop.py`: runs the 8-case matrix between the native DTLS client/server and OpenSSL `s_server`/`s_client` (-dtls1_2).

Notes: on Windows, `openssl s_server` in DTLS mode reads stdin and exits on EOF or blocks on an open pipe;
the script keeps stdin open but feeds it a single benign line.
