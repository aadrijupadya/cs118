# Project 2: Design Decisions and Tradeoffs

## 1. Building on the course's transport instead of my Project 1

**Decision.** The security layer sits on the reference `transport.cpp`, which exposes `listen_loop()` with input and output callbacks, not on my own [Project 1](../project1/) code.

**Why.** My Project 1 had stdin and stdout wired straight into `client.cpp` and `server.cpp`. Fitting it with callbacks would have meant restructuring both programs before I could start on the actual assignment. The reference transport already had the interface the security layer needed. That left `sec.c` as the only file I had to change, and any bug would be in the security code, not the transport.

**Cost.** The transport's internals aren't mine. It has its own quirks: linear-scan buffers and a single global state, among others. Its behaviour, including how it calls `input()` and `output()`, is a dependency I have to treat as fixed.

## 2. One security record per transport packet

**Decision.** `input_sec()` always writes a complete message (handshake or data) into the single packet payload it's given, and returns `0` if the message won't fit. `output_sec()` treats each payload it receives as exactly one complete message.

**Why.** The transport hands over data packet by packet, in order. Lining records up with packets means the receiver never has to buffer, reassemble or look for message boundaries. `get_tlv()` simply runs over the payload. The data path saves room for the worst case (73 bytes of overhead, see the architecture doc), so an encrypted record always fits.

**Cost.**
- This relies on a guarantee of the transport, not a property of a byte stream. If the transport ever merged or split payloads, as TCP may, the parser would break. A real TLS stack keeps a reassembly buffer and reads each record's length before parsing.
- Each packet loses 73 bytes to overhead, about 7% of a full packet. Small reads from stdin pay that full cost for every byte they send.

## 3. A switch-based state machine with small TLV helpers

**Decision.** `state_sec` drives two `switch` statements, one in `input_sec` and one in `output_sec`. All encoding goes through `put_tlv` and all decoding through `get_tlv`.

**Why.** The handshake is a fixed, linear sequence, and a switch matches the protocol diagram one case per state. Routing all parsing through one bounds-checked function (`get_tlv` refuses any TLV that would extend past its parent's length) means no case does its own pointer arithmetic on data from the network. Nested lengths were the hardest part to get right, and centralizing them fixed that.

**Cost.** The parsing in each case is fairly long, and the two certificate-parsing blocks are almost the same. A `parse_certificate()` helper would remove about 20 duplicated lines.

## 4. Two kinds of failure: exit on security errors, ignore malformed input

**Decision.** A wrong message type, a failed certificate or nonce check, or a MAC mismatch makes the program exit with a specific code (4, 1, 2, 3). A truncated or malformed inner TLV is ignored and the state doesn't change.

**Why.** The exit codes are part of the spec, and failing closed on any cryptographic failure is correct: once a check fails, nothing on the connection can be trusted. Malformed framing, on the other hand, is ignored to keep the connection alive, so one bad packet doesn't take the session down.

**Cost.** Ignoring malformed input means a broken peer can stall the handshake forever instead of failing quickly. A stricter implementation would also treat malformed handshake messages as fatal.

## 5. Encrypt-then-MAC, with the MAC checked before decryption

**Decision.** The HMAC covers `IV ‖ ciphertext`, and the receiver checks it before calling `decrypt_cipher()`.

**Why.** Encrypt-then-MAC is the order that's provably secure for CBC mode. Checking first means unauthenticated ciphertext never reaches the PKCS#7 unpadding code, which rules out padding-oracle attacks. Including the IV in the MAC stops an attacker from flipping bits in the IV to change the first plaintext block.

**Cost / weaknesses.**
- The tag is compared with `memcmp`, which isn't constant-time. In theory an attacker could learn the expected MAC byte by byte from timing. `CRYPTO_memcmp` would fix this with a one-line change.
- The MAC doesn't include a record sequence number. An attacker on the path who can forge transport headers could replay or reorder data records without breaking the MAC. TLS prevents this by putting an implicit sequence number into every MAC.
- Both directions use the same `enc` and `mac` keys, so in principle a record could be reflected back to its sender. TLS derives separate client-write and server-write keys.

## 6. Key exchange: ephemeral client key, static server key

**Decision**, set by the spec. The client generates a fresh P-256 key each run. The server uses its long-term `server_key.bin` for both signing and ECDH.

**Why.** It keeps the handshake to two flights after the Hello. The server's ECDH public key is the one in its CA-signed certificate, so authentication and key exchange are tied together without a separate signed key share.

**Cost.** There's no forward secrecy for the server's side. Anyone who later gets `server_key.bin` and recorded a session's traffic can recompute that session's secret using the client's public key, which was sent in the clear. TLS 1.3 requires ephemeral keys on both sides, with the server signing its key share.

## 7. A self-signed client certificate and nonce signatures

**Decision.** The client's certificate is self-signed. The server checks it only against the public key inside it, and then checks the client's signature over `nonce_s`.

**Why.** As covered in the conceptual answers in [project/README.md](project/README.md), the server doesn't need to know *who* the client is. It needs the client to (a) own the key it will use for ECDH and (b) be present in this session, not replaying an old one. The self-signature proves (a), and signing a fresh random nonce proves (b). For the server, the CA-signed certificate proves identity, and signing `nonce_c` proves it's present.

**Cost.** Anyone can be a client. This is like ordinary HTTPS, where only the server is authenticated.

## 8. Deriving keys lazily, at most once

**Decision.** `ensure_session_keys()` checks a `keys_derived` flag. The client derives keys when it builds the Key Exchange Request, and the server derives them after verifying it.

**Why.** Each side derives keys at the first point it has both its own private key and a verified peer public key. The flag protects against the transport calling `input_sec` again in the same state and redoing ECDH or HKDF.

## 9. Variable-length arrays on the stack

**Decision.** Temporary buffers (`inner[inner_len]`, `pt[max_pt]`, `cipher[...]`) are C99 variable-length arrays.

**Why.** Every size is bounded by `MAX_PAYLOAD` (1012) plus a small constant, so the stack usage is safe and there's no `malloc`/`free` to get wrong.

**Cost.** VLAs are optional in C11 and later, and aren't standard C++. Fixed `MAX_PAYLOAD`-sized arrays would be just as cheap and more portable.

## Summary of known weaknesses

| Weakness | Severity in this setting | Fix |
|---|---|---|
| No forward secrecy for the server's side | Medium | Ephemeral server key share, signed by the certificate key |
| No record sequence number in the MAC | Medium | Include a per-direction counter in the HMAC input |
| Same keys used in both directions | Low | Derive separate keys for each direction with HKDF `info` labels |
| `memcmp` on the MAC isn't constant-time | Low | `CRYPTO_memcmp` |
| `Finished` has no transcript hash | Low (nonce signatures already cover freshness) | MAC over all handshake messages |
| Records must line up with packets | Correctness depends on the transport | Reassembly buffer that reads records by their length field |
