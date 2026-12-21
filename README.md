# CS 118: Computer Networks (UCLA)

My projects for CS 118, Computer Networks, at UCLA (Fall 2026). Across the three of them, the work goes from sending raw datagrams to running an authenticated, encrypted channel over UDP.

| Project | Topic | Language | Docs |
|---|---|---|---|
| [Project 0](project0starterf26/) | UDP sockets | C | [Architecture](project0starterf26/ARCHITECTURE.md) · [Design decisions](project0starterf26/DESIGN_DECISIONS.md) |
| [Project 1](project1/) | Reliable transport over UDP | C++ | [Architecture](project1/ARCHITECTURE.md) · [Design decisions](project1/DESIGN_DECISIONS.md) |
| [Project 2](project2starterf26/) | Security layer over the transport | C / C++ | [Architecture](project2starterf26/ARCHITECTURE.md) · [Design decisions](project2starterf26/DESIGN_DECISIONS.md) |

Each project folder has a README (build, run, file layout), an architecture doc (how the pieces fit together), and a design-decisions doc (what was chosen, why, what it costs, and known limitations).

## Project 0: UDP sockets

A client and server that exchange data over UDP using the BSD socket API. Sockets and standard input are non-blocking, so each side can send and receive from a single loop.

## Project 1: Reliable transport

A TCP-like protocol built on top of UDP:

- Three-way handshake with randomized initial sequence numbers
- Sliding window of up to 20 packets (1012-byte payloads)
- Cumulative acknowledgements
- Retransmission after a 1-second timeout, and fast retransmit on 3 duplicate ACKs
- Buffering of out-of-order packets

Written answers to the conceptual questions are in [question.md](project1/project/question.md).

## Project 2: Security

A TLS-inspired handshake and encrypted data channel on top of a reliable transport layer:

- Certificate verification against a trusted CA key
- Nonce signatures (ECDSA) so each side proves it holds its private key
- ECDH key exchange on the P-256 curve, with keys derived using HKDF-SHA256
- AES-256-CBC encryption with HMAC-SHA256 integrity checks
- Messages encoded as type-length-value (TLV) records

The transport layer and the OpenSSL wrappers (`security.c`, `security.h`) come from the course starter code. My work is mainly the handshake and record handling in [sec.c](project2starterf26/project/sec.c). My submitted design notes and conceptual answers are in the [project README](project2starterf26/project/README.md).

## Building and running

Each project builds from its own `project/` directory:

```bash
cd project1/project   # or another project
make
./server <port>
./client <hostname> <port>   # in a second terminal
```

Project 2 also needs OpenSSL 3. Its programs read key files from the current directory, so run them from a directory containing the files in [keys/](project2starterf26/keys/). On macOS you may need to point the compiler at your OpenSSL headers and libraries.

## Academic integrity

This repository is a private record of my own coursework. Please do not copy it or submit any of it as your own.
