# Project 1: Reliable Transport over UDP

A TCP-like reliable byte stream built on UDP, written in C++17. Two programs, `server` and `client`, set up a connection with a three-way handshake and then exchange stdin/stdout data in both directions. Bytes arrive in order and exactly once, even when the network drops, reorders or duplicates packets.

## Features

- Three-way handshake (SYN, SYN-ACK, ACK) with random initial sequence numbers. The client's first data rides on the final ACK.
- Sliding window of up to 20 × 1012 bytes in flight.
- Cumulative byte-level acknowledgements, piggybacked on data packets.
- Retransmission after a 1-second timeout, and fast retransmit after 3 duplicate ACKs.
- Out-of-order packets are buffered on the receiving side and delivered once the gap is filled.
- Packets from any address other than the connected peer are ignored.

## Documentation

| Document | Contents |
|---|---|
| [ARCHITECTURE.md](ARCHITECTURE.md) | Packet format, connection state machine, sender and receiver logic, event loop |
| [DESIGN_DECISIONS.md](DESIGN_DECISIONS.md) | Design choices, their costs, and known limitations |
| [question.md](project/question.md) | Written answers to the conceptual questions (CRC coverage, memory exhaustion attacks, random ISNs) |

## Files

```
project1/
├── Makefile             # Runs the course autograder in Docker
└── project/
    ├── Makefile         # Builds ./server and ./client
    ├── consts.h         # Packet struct, sizes, timeouts, debug helpers (course-provided)
    ├── transport.h/.cpp # Shared helpers: make_packet, send_packet, valid_packet, random_seq
    ├── server.cpp       # Passive side: waits for a SYN, then runs the data loop
    ├── client.cpp       # Active side: sends a SYN, then runs the data loop
    ├── question.md      # Conceptual answers
    └── AI_logs.txt      # Link to the AI-assistance log the course requires
```

## Build and run

```bash
cd project
make
./server 8080 > received.txt            # terminal 1
./client localhost 8080 < somefile      # terminal 2
```

Both sides are full duplex, so you can also pipe data into the server or type into either terminal. Diagnostic output, if any, goes to stderr. Neither program exits on its own; stop them with Ctrl-C.

## Autograder

From this directory, `make run` runs the course's Docker autograder against `project/` and writes `results/results.json`.
