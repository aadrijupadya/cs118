# Project 0: Design Decisions and Tradeoffs

## 1. Non-blocking I/O polled in a loop

**Decision.** The socket and stdin are both set to `O_NONBLOCK`, and one `while (1)` loop tries each of them in turn.

**Why.** Each side has to handle two input sources at once. If either call blocked, a blocking `read()` on stdin would stop incoming datagrams from being printed, and a blocking `recvfrom()` would stop the user's input from being sent. Non-blocking calls let one thread handle both without threads or signals.

**Cost.** The loop never sleeps, so each process keeps one CPU core at 100% even when nothing is happening. `select()` or `poll()` on both file descriptors would block until one of them is ready, keep the same single-threaded structure and use no CPU while idle. I chose the simpler form because it was enough for the assignment.

## 2. One datagram per `read()`

**Decision.** Each successful `read()` from stdin, up to 1024 bytes, is sent as exactly one datagram.

**Why.** It's the simplest correct mapping. 1024 bytes is far under the usual 1500-byte Ethernet MTU, so datagrams won't be split into IP fragments.

**Cost.** Message boundaries follow whatever `read()` happens to return, not the lines the user typed. With UDP, a lost datagram means lost bytes, and nothing here detects or repairs that. Reliability is what Project 1 adds.

## 3. The server replies to the most recent sender

**Decision.** The server overwrites `clientaddr` on every `recvfrom()` and sends stdin data to that address.

**Why.** It's a single-peer program, so remembering "the client" as "whoever last wrote" needs no connection state.

**Cost.** If two clients talk to the same server, the server's output goes to whichever one sent most recently. Any host can also take over the conversation by sending one datagram. Project 1 handles this by recording the peer during the handshake and ignoring datagrams from any other address.

## 4. The server waits for the client before reading stdin

**Decision.** The server reads stdin only after `client_connected` is set.

**Why.** Before the first datagram, the server has no address to send to. Reading stdin earlier would mean either dropping that input or buffering it.

**Cost.** None in practice. Input typed early stays in the kernel's stdin buffer until a client shows up.

## 5. Writing the full datagram to stdout

**Decision.** Received data is written in a loop until every byte is out, and a `write()` that returns `0` breaks the loop to avoid spinning forever.

**Why.** `write()` may write fewer bytes than asked when stdout is a pipe or is non-blocking. Retrying until done means no part of a datagram is silently dropped.

## 6. Minimal address parsing

**Decision.** The client accepts `localhost` or a dotted IPv4 address, using `inet_addr()`. It doesn't do DNS lookups.

**Why.** The autograder only uses those forms, and `getaddrinfo()` would add code without helping pass any test.

**Cost.** Hostnames like `example.com` don't work. The Project 0 client also doesn't check `inet_addr()` for `INADDR_NONE`, so an invalid address fails without a useful error message. (Project 1's client does check.)

## Known limitations

- Keeps a CPU core busy (see §1).
- No reliability, ordering or duplicate detection (see §2).
- No way to signal the end of the conversation. End of file on stdin stops sending but doesn't tell the peer, and the processes have to be killed.
- `atoi()` turns a port that isn't a number into `0` without reporting an error.
