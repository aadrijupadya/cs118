# Project 2: Architecture

## Layers

```
            stdin / stdout
                  ▲  │
        output_io │  │ input_io            io.cpp
                  │  ▼
        ┌──────────────────────┐
        │   Security layer     │            sec.c  (handshake + records)
        │  input_sec/output_sec│ ──uses──►  security.c (OpenSSL wrappers)
        └──────────────────────┘
                  ▲  │
         output() │  │ input()               function pointers
                  │  ▼
        ┌──────────────────────┐
        │  Reliable transport  │            transport.cpp  listen_loop()
        └──────────────────────┘
                  ▲  │
                 UDP socket
```

The transport doesn't know about stdin. [client.cpp](project/client.cpp) and [server.cpp](project/server.cpp) call `init_sec(...)` and then `listen_loop(sockfd, addr, state, input_sec, output_sec)`. From then on:

- When the transport has room in its window, it calls **`input_sec(buf, max_len)`** and sends whatever bytes come back as the payload of one packet.
- For each in-order packet it delivers, the transport calls **`output_sec(buf, len)`** with exactly that packet's payload.

So the security layer is a pull/push filter between the transport and `io.cpp`. During the handshake it makes up its own messages. In the data phase it reads plaintext from `input_io()` and writes plaintext with `output_io()`.

## Security state machine

The states are in [constsSecurity.h](project/constsSecurity.h), and `state_sec` holds the current one. Each state's name says which side it belongs to and what that side is waiting to do.

| Client state | Trigger | Next |
|---|---|---|
| `CLIENT_CLIENT_HELLO_SEND` | transport asks for input | send Client Hello → `CLIENT_SERVER_HELLO_AWAIT` |
| `CLIENT_SERVER_HELLO_AWAIT` | Server Hello received and verified | `CLIENT_KEY_EXCHANGE_REQUEST_SEND` |
| `CLIENT_KEY_EXCHANGE_REQUEST_SEND` | transport asks for input | derive keys, send Key Exchange Request → `CLIENT_FINISHED_AWAIT` |
| `CLIENT_FINISHED_AWAIT` | Finished received | `DATA_STATE` |

| Server state | Trigger | Next |
|---|---|---|
| `SERVER_CLIENT_HELLO_AWAIT` | Client Hello received | `SERVER_SERVER_HELLO_SEND` |
| `SERVER_SERVER_HELLO_SEND` | transport asks for input | send Server Hello → `SERVER_KEY_EXCHANGE_REQUEST_AWAIT` |
| `SERVER_KEY_EXCHANGE_REQUEST_AWAIT` | Key Exchange Request received and verified | derive keys → `SERVER_FINISHED_SEND` |
| `SERVER_FINISHED_SEND` | transport asks for input | send Finished → `DATA_STATE` |

`input_sec()` handles the *send* states and `output_sec()` handles the *await* states. Any state that has nothing to send returns `0` from `input_sec()`, and the transport then sends no packet.

## Handshake

```mermaid
sequenceDiagram
    participant C as Client
    participant S as Server
    Note over C: generate ephemeral P-256 key,<br/>self-signed cert, nonce_c
    Note over S: load server_key.bin,<br/>server_cert.bin, nonce_s
    C->>S: Client Hello { nonce_c }
    S->>C: Server Hello { nonce_s, cert_S, Sign_S(nonce_c) }
    Note over C: verify cert_S with CA key (exit 1)<br/>verify Sign_S(nonce_c) (exit 2)<br/>ECDH(c_priv, S_pub) → HKDF → enc, mac
    C->>S: Key Exchange Request { cert_C, Sign_C(nonce_s) }
    Note over S: verify cert_C is self-signed (exit 1)<br/>verify Sign_C(nonce_s) (exit 2)<br/>ECDH(S_priv, c_pub) → HKDF → enc, mac
    S->>C: Finished { }
    C-->>S: Data { IV, AES-CBC(pt), HMAC(IV‖CT) }
    S-->>C: Data { ... }
```

The Client Hello goes out as the third packet of the transport handshake (`CLIENT_AWAIT_2`), so the security handshake doesn't need an extra round trip.

## TLV encoding

Every message is `type (1 byte) | length (2 bytes, big-endian) | value`, and values can contain more TLVs.

```
Client Hello          0x00 ─┬─ 0x01 nonce (32)

Server Hello          0x10 ─┬─ 0x11 nonce (32)
                            ├─ 0xA0 certificate ─┬─ 0xA1 public key (DER)
                            │                    └─ 0xA2 CA signature over public key
                            └─ 0x12 signature over client nonce

Key Exchange Request  0x20 ─┬─ 0xA0 certificate ─┬─ 0xA1 public key (DER)
                            │                    └─ 0xA2 self-signature over public key
                            └─ 0x22 signature over server nonce

Finished              0x30   (empty)

Data                  0x40 ─┬─ 0x41 IV (16)
                            ├─ 0x42 ciphertext (AES-256-CBC, PKCS#7)
                            └─ 0x43 HMAC-SHA256(IV ‖ ciphertext) (32)
```

Two small helpers in [sec.c](project/sec.c) do all the encoding and parsing:

- `put_tlv(dst, type, val, len)` writes one header and value, and returns the number of bytes written. Certificates are already TLV-encoded (`0xA0 …`) when loaded, so they're copied in as-is.
- `get_tlv(buf, buf_len, &off, &type, &val, &len)` reads the TLV at `off`, checks that the header and value both fit inside `buf_len`, then advances `off`. Every parse step goes through it, so no read goes past the end of the buffer.

## Key management

| | Client | Server |
|---|---|---|
| Private key | Generated fresh each run (`generate_private_key`) | Loaded from `server_key.bin` |
| Certificate | Self-signed at startup (`derive_self_signed_certificate`) | Loaded from `server_cert.bin` (signed by the CA) |
| Trust anchor | `ca_public_key.bin` | None. The client's certificate is only checked for self-consistency |
| Session keys | Derived before sending the Key Exchange Request | Derived after verifying the Key Exchange Request |

`ensure_session_keys()` runs `derive_secret()` (ECDH) and then `derive_keys()` (HKDF with `info="enc"` and `info="mac"`), at most once per process.

## Data records

**Sending** (`input_sec`, `DATA_STATE`):
1. Work out the plaintext budget: `max_len - 73`. The 73 bytes cover the outer TLV header (3), the IV TLV (19), worst-case PKCS#7 padding (16) and the MAC TLV (35).
2. Read up to that many bytes from `input_io()`. If there are none, send nothing.
3. `encrypt_data()` creates a random IV and encrypts. `hmac()` then runs over `IV ‖ ciphertext`.
4. Build `0x40 { 0x41 IV, 0x42 CT, 0x43 MAC }` into the transport's buffer.

**Receiving** (`output_sec`, `DATA_STATE`):
1. Parse the TLVs and check their lengths (IV = 16, MAC = 32, ciphertext not empty).
2. Recompute the HMAC over `IV ‖ CT` and compare. If it doesn't match, **exit 3** before decrypting.
3. Decrypt and pass the plaintext to `output_io()`.

With a full 1012-byte transport payload, each record carries up to 939 bytes of plaintext.

## Error handling

| Condition | Response |
|---|---|
| Top-level type isn't what the current state expects | `exit(4)` |
| Certificate signature check fails | `exit(1)` |
| Nonce signature check fails | `exit(2)` |
| MAC mismatch | `exit(3)` |
| Truncated or malformed inner TLV | Message ignored (no state change) |
| Payload shorter than 3 bytes (e.g. a pure transport ACK) | Ignored |
