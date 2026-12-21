# Project 0: Architecture

## Overview

There are two programs, [server.c](project/server.c) and [client.c](project/client.c). Each is a single `main` function with the same layout: set up a UDP socket, make it and standard input non-blocking, then loop forever moving bytes between the two.

```
        client                                        server
 ┌────────────────────┐                      ┌────────────────────┐
 │ stdin ──read()──┐  │      UDP datagram    │  ┌──recvfrom()     │
 │                 └──┼─────sendto()────────►│──┘    └─write()──► stdout
 │                    │                      │                    │
 │ stdout ◄─write()─┐ │      UDP datagram    │  ┌──read()◄── stdin │
 │       recvfrom()─┘◄┼──────────────────────┼──┘  sendto()       │
 └────────────────────┘                      └────────────────────┘
```

Both directions run at the same time. Neither side waits for the other to finish.

## Setup

| Step | Server | Client |
|---|---|---|
| Parse arguments | `<port>` | `<hostname> <port>` |
| Create socket | `socket(AF_INET, SOCK_DGRAM, 0)` | same |
| Non-blocking I/O | `fcntl(..., O_NONBLOCK)` on the socket and on `STDIN_FILENO` | same |
| Address | `bind()` to `INADDR_ANY:<port>` | Build `sockaddr_in` from `inet_addr(hostname)`; `localhost` is mapped to `127.0.0.1` |

The client never calls `bind()`. The kernel gives it an ephemeral port the first time it calls `sendto()`.

## Event loop

Each pass through the `while (1)` loop does two non-blocking steps:

1. **Socket to stdout.** `recvfrom()` up to 1024 bytes. If a datagram arrived, write all of it to stdout, looping until every byte is written because `write()` can return a partial count. `EAGAIN`/`EWOULDBLOCK` means nothing arrived, and the loop moves on.
2. **Stdin to socket.** `read()` up to 1024 bytes from stdin. If any bytes came in, send them as one datagram with `sendto()`. A return of `0` means end of file: the program sets `stdin_eof` and stops reading stdin, but keeps receiving.

Any other error from a system call is printed with `perror()` and ends the program.

## How the two sides find each other

- **Server.** The server doesn't know who to reply to until a client writes first. `recvfrom()` stores the sender's address in `clientaddr` and sets `client_connected`. Only after that does the server start reading its own stdin. Every reply goes to whichever address sent the most recent datagram.
- **Client.** The client starts with the server's address. It passes that same `serveraddr` struct to `recvfrom()`, so the struct is overwritten with the address of whoever last sent the client a datagram.

## Buffers

Each side has one 1024-byte stack buffer, and both directions share it. That's safe because the loop is single-threaded and each step finishes with the buffer before the next step starts.

## Shutdown

There's no shutdown message. Reaching end of file on stdin only stops sending. A process exits on a fatal error or when it is killed.
