# Project 0: UDP Sockets

A client and a server, written in C, that send messages to each other over UDP with the BSD socket API. Whatever you type into one side's standard input shows up on the other side's standard output, in both directions at once.

This is the warm-up project for CS 118. There's no reliability yet: a datagram that gets lost stays lost. [Project 1](../project1/) adds reliable delivery on top.

## Documentation

| Document | Contents |
|---|---|
| [ARCHITECTURE.md](ARCHITECTURE.md) | Program structure, the event loop, and how data moves between stdin, the socket and stdout |
| [DESIGN_DECISIONS.md](DESIGN_DECISIONS.md) | Why things are built the way they are, what that costs, and known limitations |
| [project0qs.pdf](project/project0qs.pdf) | Written answers to the assignment's questions |

## Files

```
project0starterf26/
├── Makefile           # Runs the course autograder in Docker
└── project/
    ├── Makefile       # Builds ./server and ./client
    ├── server.c       # Binds to a port and talks to whichever client last wrote to it
    ├── client.c       # Sends to a given IPv4 address and port
    └── project0qs.pdf # Written answers
```

## Build and run

```bash
cd project
make
./server 8080                # terminal 1
./client localhost 8080      # terminal 2
```

Type a line in the client and it shows up on the server. When the server has received its first datagram, it knows the client's address and can reply.

The client takes either `localhost` or a dotted IPv4 address (for example `127.0.0.1`). It does not resolve hostnames through DNS.

## Autograder

From this directory (not `project/`), `make run` pulls the course's autograder image, runs it against `project/`, and writes the results to `results/results.json`. You need Docker.
