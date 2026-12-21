# Project 1: Design Decisions and Tradeoffs

## 1. One event loop per program, no threads

**Decision.** Each program is a single-threaded loop around a non-blocking socket and non-blocking stdin, the same structure as Project 0.

**Why.** Sending, receiving and timers all share state (`send_base`, `unacked`, `expected_seq`). One thread means no locks and no races, and the order of events is easy to follow in a debugger or in logs.

**Cost.** The loop busy-polls, so it keeps one CPU core at 100%. Blocking in `poll()` with a timeout equal to the time left on the retransmission timer would keep the same structure and use no CPU while idle.

## 2. Shared helpers, protocol logic written out in each `main()`

**Decision.** Packet building, sending, checking and ISN generation live in `transport.cpp`. The handshake, receiver and sender logic are written in full in both `client.cpp` and `server.cpp`.

**Why.** The two programs differ mainly in the handshake, and having each one's whole lifecycle in one file made it easier to step through the state machine while developing.

**Cost.** About 120 lines of receiver and sender code are duplicated, and the copies have already drifted apart (see §7). A shared `Connection` struct with `on_packet()`, `pump_stdin()` and `check_timers()` would fix that. Project 2's starter transport takes that approach, with one `listen_loop()` that takes callbacks.

## 3. Buffering out-of-order packets on the receiving side

**Decision.** Out-of-order packets inside the window are stored in a `std::map` keyed by sequence number. When the gap fills, they're delivered in order.

**Why.** Pure Go-Back-N would throw away everything after a loss and make the sender resend the whole window. Buffering means one lost packet costs one retransmission. A map keyed by `seq` makes "is the next expected packet buffered?" an O(log n) lookup, and a packet that arrives twice simply replaces its earlier copy.

**Cost.** Each entry holds a full 1024-byte `packet` struct, even if the payload is a few bytes. The window check keeps the map bounded, but a hostile peer sending 1-byte packets at every offset could still fill about 20K entries (around 20 MB). Limiting the total payload bytes buffered, not just the offset range, would close that.

## 4. Cumulative ACKs and resending only the oldest packet

**Decision.** ACKs are cumulative byte offsets, as in TCP. Both the timeout and fast retransmit resend only `unacked.front()`, not the whole window.

**Why.** Because the receiver buffers out-of-order data (§3), the oldest unacknowledged packet is usually the only one missing. Resending just that packet fills the gap, and one cumulative ACK then covers everything buffered behind it. This is the TCP Reno approach, and it avoids flooding the link.

**Cost.** If several packets in one window are lost, each gap costs its own round trip (or timeout) to discover. SACK would let the sender learn about every gap at once.

## 5. Trimming partially acknowledged packets

**Decision.** If an ACK lands in the middle of a buffered packet, the front of that packet is cut off (`memmove`, then update `seq` and `length`) instead of resending the whole packet.

**Why.** The receiver already handles partial overlaps, but trimming keeps `unacked` exactly in step with `send_base`. Any retransmission then starts at the first byte that hasn't been acknowledged.

**Cost.** This changes the queue entry in place. It's contained (the deque owns its packets and nothing else points to them) and saves a copy, but it's the one place where the sender's history is mutated rather than replaced.

## 6. Fixed 1-second RTO and a fixed window

**Decision.** `RETRANSMISSION_TIME` is a constant 1 s with no exponential backoff. The window is a constant 20 × 1012 bytes. There's no congestion control and no window advertised by the receiver.

**Why.** The spec sets both values, and the autograder's simulated link is shaped around them. Estimating RTT (Jacobson/Karels) and running congestion control are separate projects.

**Cost.** On a fast local link, 1 s is very conservative, so each timeout stalls the stream for a long time. On a congested link, a fixed window that never backs off makes congestion worse.

## 7. Duplicate-ACK counting differs between client and server

**Observation.** The client counts a duplicate ACK only when the packet has no payload (`length == 0`), which matches TCP's rule. The server counts any packet whose `ack == send_base`, including data packets that just happen to carry an unchanged ack number.

**Effect.** When the client is sending data and the server is waiting on an ACK, the server's fast retransmit can fire too early. That costs some extra bandwidth but doesn't break correctness, because the receiver drops duplicates. This is a side effect of the duplication in §2. The fix is to apply the client's `length == 0` check in `server.cpp` as well.

## 8. Piggybacking data on the final handshake ACK

**Decision.** When the client receives the SYN-ACK, it does one non-blocking read of stdin. If data is ready, it goes out with the third handshake packet.

**Why.** It saves a round trip on short transfers, and the autograder checks for it. The packet is also added to `unacked`, so if the final ACK is lost, normal retransmission recovers the data.

## 9. ISN range and sequence-number wraparound

**Decision.** `random_seq()` picks from `[0, 0x7FFFFFFE]`, and sequence comparisons use plain unsigned `<` and `>`.

**Why.** Limiting the ISN to the lower half of the 32-bit space leaves about 2 GiB before wraparound. That's far beyond any test transfer, and it means no serial-number arithmetic is needed. The randomness serves the reasons given in [question.md](project/question.md): delayed packets from an earlier connection are unlikely to fit the new sequence space, and sequence numbers are harder to guess.

**Cost.** Streams longer than about 2 GiB would break. `mt19937` is also not a cryptographically secure generator, so a determined attacker could predict its ISNs. Real TCP stacks use a keyed hash (RFC 6528).

## 10. Locking to the first peer

**Decision.** The address that sends the first SYN becomes the peer. Every later packet from any other address is ignored.

**Why.** It's a one-connection protocol, and this stops a stray or spoofed sender from injecting data or ACKs, which was a weakness in Project 0.

**Cost.** The server can serve only one client for its whole lifetime.

## Known limitations

- No FIN/teardown. End of file on stdin stops sending, but the peer is never told, and both processes run until they're killed.
- Busy-polling CPU use (§1), fixed RTO and window (§6), and a server-only bug in duplicate-ACK counting (§7).
- No checksum. A corrupted packet with a valid length is accepted. [question.md](project/question.md) covers which fields a CRC should cover.
