# Project 2: Security Layer over Reliable Transport

A small TLS-like protocol that runs on top of a reliable transport over UDP. Before any application data moves, client and server authenticate, agree on a shared secret using ephemeral-static ECDH, and derive encryption and MAC keys. After that, every byte of stdin is sent as an AES-256-CBC + HMAC-SHA256 record.

## What it does

- **Server authentication.** The server presents a certificate signed by a trusted CA. The client checks it against `ca_public_key.bin`.
- **Proof of key possession.** Each side signs the other's random 32-byte nonce with ECDSA, which proves it holds the private key behind its certificate.
- **Key agreement.** ECDH on P-256 produces a shared secret. HKDF-SHA256 expands it into separate encryption and MAC keys.
- **Protected data.** Records use encrypt-then-MAC. The receiver verifies the HMAC before it decrypts anything.
- **Wire format.** Every message is built from nested type-length-value (TLV) records.

On a security failure the program exits with a specific code: `1` bad certificate, `2` bad nonce signature, `3` bad MAC, `4` unexpected message type.

## Who wrote what

| Component | Author |
|---|---|
| [sec.c](project/sec.c): handshake state machine, TLV encoding and parsing, data records | **Me** |
| [security.c](project/security.c) / [security.h](project/security.h): OpenSSL 3 wrappers (keys, ECDSA, ECDH, HKDF, AES, HMAC) | Course starter |
| [transport.cpp](project/transport.cpp): reliable transport with the `listen_loop()` callback interface | Course reference solution for Project 1 |
| [client.cpp](project/client.cpp), [server.cpp](project/server.cpp), [io.cpp](project/io.cpp), [gen_cert.c](project/gen_cert.c) | Course starter |

## Documentation

| Document | Contents |
|---|---|
| [ARCHITECTURE.md](ARCHITECTURE.md) | The layers, the handshake message flow, the TLV layout and the state machine |
| [DESIGN_DECISIONS.md](DESIGN_DECISIONS.md) | Security and engineering tradeoffs, and known weaknesses |
| [project/README.md](project/README.md) | The README I submitted: design notes, problems I ran into, and conceptual answers |

## Build

Requires OpenSSL 3 (`libcrypto`).

```bash
cd project
make
```

On macOS with Homebrew, point the compiler at OpenSSL first:

```bash
export CPATH="$(brew --prefix openssl@3)/include"
export LIBRARY_PATH="$(brew --prefix openssl@3)/lib"
make
```

## Run

Both programs load key material from the **current working directory**, so copy in the files from [keys/](keys/) first:

```bash
cp ../keys/*.bin .
./server 8080 > received.txt          # needs server_cert.bin, server_key.bin
./client localhost 8080 < somefile    # needs ca_public_key.bin
```

Handshake progress (`SEND CLIENT HELLO`, `RECV SERVER HELLO`, …) and transport diagnostics are printed to stderr.

## Autograder

From this directory, `make run` runs the course's Docker autograder against `project/`. The autograder generates its own keys, so the code must not depend on the exact contents of `keys/`.
