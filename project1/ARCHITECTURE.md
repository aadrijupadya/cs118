# Project 1: Architecture

## Layout

```
 client.cpp                         server.cpp
 ┌──────────────────────┐           ┌──────────────────────┐
 │ handshake (active)   │           │ handshake (passive)  │
 │ receiver logic       │           │ receiver logic       │
 │ sender window        │           │ sender window        │
 │ timers               │           │ timers               │
 └─────────┬────────────┘           └─────────┬────────────┘
           │        transport.cpp (shared)    │
           └──────► make_packet / send_packet ◄┘
                    valid_packet / random_seq
                              │
                         UDP socket
```

[transport.cpp](project/transport.cpp) holds the code both sides use for building, sending and checking packets. Each `main()` holds its own connection state and event loop. The client and server are nearly symmetric: they differ only in how the handshake starts.

## Packet format

The packet is defined in [consts.h](project/consts.h). Every field is in network byte order.

```
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+---------------------------------------------------------------+
|                       Acknowledgement number                  |
+---------------------------------------------------------------+
|                          Sequence number                      |
+-------------------------------+---------------+---------------+
|            Length             |     Flags     |    Unused     |
+-------------------------------+---------------+---------------+
|                     Payload (0..1012 bytes)                   |
+---------------------------------------------------------------+
```

- Header: 12 bytes (`PACKET_HEADER_SIZE`). The largest datagram is 1024 bytes.
- Flags: bit 0 is `SYN` (`0x01`) and bit 1 is `ACK` (`0x02`).
- Sequence and acknowledgement numbers count bytes, as in TCP. A SYN uses up one sequence number.

**Helpers**

| Function | Purpose |
|---|---|
| `make_packet(seq, ack, flags, data, len)` | Builds a packet in network byte order. If `len > MAX_PAYLOAD` or `data` is missing, it returns an all-zero packet |
| `send_packet(fd, peer, pkt)` | Sends only header + `length` bytes, not the whole 1024-byte struct. Returns `true` only if every byte was sent |
| `valid_packet(pkt, n)` | Accepts a datagram only if `n == header + length` and `length ≤ 1012` |
| `random_seq()` | Picks an ISN uniformly from `[0, 0x7FFFFFFE]` using a seeded `mt19937` |

## Connection state machine

The states are in `ConnectionState` in [transport.h](project/transport.h): `WAITING`, `SYN_SENT`, `SYN_RECEIVED`, `CONNECTED`.

```mermaid
sequenceDiagram
    participant C as Client
    participant S as Server
    Note over C: SYN_SENT
    Note over S: WAITING
    C->>S: SYN seq=x
    Note over S: SYN_RECEIVED
    S->>C: SYN|ACK seq=y ack=x+1
    Note over C: CONNECTED
    C->>S: ACK seq=x+1 ack=y+1 (+ first stdin bytes, if any)
    Note over S: CONNECTED
    C-->>S: data / ACKs
    S-->>C: data / ACKs
```

**Handling loss during the handshake**

| Lost packet | Recovery |
|---|---|
| SYN | The client resends the SYN every second while in `SYN_SENT` |
| SYN-ACK | The server resends the SYN-ACK every second while in `SYN_RECEIVED`. A duplicate SYN from the client also triggers an immediate resend |
| Final ACK | The server keeps resending the SYN-ACK. A `CONNECTED` client that gets a duplicate SYN-ACK resends `final_ack` with its current ack number. If the final ACK carried data, that data is also in `unacked` and the retransmit timer recovers it |

The server enters `CONNECTED` only for an ACK with `ack == y+1` and `seq == x+1`. In the same loop pass, that packet also goes through the data path, so data piggybacked on it is delivered.

## Receiver

Data is accepted only in `CONNECTED`, only from the recorded peer, and only from packets without SYN. `expected_seq` is the next byte the receiver will deliver.

| Case | Action |
|---|---|
| `seq == expected_seq` | Write the payload to stdout and advance `expected_seq`. Then deliver any buffered packets that now line up |
| `expected_seq < seq < expected_seq + MAX_WINDOW` | Store in `out_of_order` (`std::map<uint32_t, packet>`, keyed by `seq`) |
| `seq < expected_seq < seq + length` (partial overlap) | Skip the bytes already delivered, write the rest, then deliver buffered packets |
| Anything else (old duplicate, or beyond the window) | Drop |

Every packet that carries data gets an ACK (`seq = next_seq`, `ack = expected_seq`), even an old duplicate. That way a sender whose ACK was lost still learns where the receiver is.

## Sender

| Variable | Meaning |
|---|---|
| `send_base` | Oldest byte not yet acknowledged |
| `next_seq` | Next byte to send |
| `unacked` | `std::deque<packet>` of packets sent but not yet acknowledged, oldest first |
| `pending_pkt` / `has_pending` | A packet that `sendto()` didn't accept, held for retry |

**Sending.** Each loop pass, if `next_seq - send_base < MAX_WINDOW`, the sender reads up to `min(1012, space left in window)` bytes from stdin and sends them with the ACK flag set and the current `expected_seq` piggybacked. The packet is added to `unacked`. If `sendto()` fails, the packet becomes `pending_pkt` and is retried, with a fresh ack number, before any new stdin is read.

**When an ACK arrives** with `ack` field `a`:
- `send_base < a ≤ next_seq` (new data acknowledged): set `send_base = a`, reset the duplicate count, restart the timer, and pop every fully acknowledged packet from `unacked`. If `a` lands inside a packet, trim that packet's front in place (`memmove`) so a later retransmission sends only the bytes not yet acknowledged.
- `a == send_base` with data outstanding: count it as a duplicate. On the third, retransmit `unacked.front()` (fast retransmit).

**Timer.** One timer covers the oldest unacknowledged packet. If no ACK that moves `send_base` forward arrives for `RETRANSMISSION_TIME` (1 s), resend `unacked.front()` and restart the timer.

## Event loop

Both `main()`s run one busy loop with these steps:

1. `recvfrom()` without blocking, check the datagram with `valid_packet()`, then:
   - handshake transitions
   - ACK processing (sender side)
   - payload processing and ACK generation (receiver side)
2. If connected and stdin is still open: send a pending packet, or read stdin and send a new one if the window has room.
3. Handshake retransmission timers (`SYN_SENT` / `SYN_RECEIVED`).
4. Data retransmission timer.

Timers use `std::chrono::steady_clock`, so changes to the wall clock don't affect them.
