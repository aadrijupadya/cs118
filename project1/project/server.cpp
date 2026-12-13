
#include "transport.h"

#include <sys/socket.h>
#include <arpa/inet.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <chrono>
#include <stdlib.h>
#include <deque>
#include <algorithm>
#include <fcntl.h>
#include <stdbool.h>
#include <map>

int main(int argc, char* argv[]) {
    /* 0. Parse arguments */
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <port>\n", argv[0]);
        return 1;
    }
    int port = atoi(argv[1]);

    /* 1. Create UDP socket */
    int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sockfd < 0) { 
        perror("socket"); 
        return 1; 
    }

    // Make socket nonblocking
    int flags = fcntl(sockfd, F_GETFL, 0);
    if (flags < 0 || fcntl(sockfd, F_SETFL, flags | O_NONBLOCK) < 0) { 
        perror("fcntl"); 
        return 1; 
    }

    // Make stdin nonblocking
    int stdin_flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    if (stdin_flags < 0 || fcntl(STDIN_FILENO, F_SETFL, stdin_flags | O_NONBLOCK) < 0) { 
        perror("fcntl"); 
        return 1; 
    }

    /* 2. Construct server address */
    struct sockaddr_in servaddr{};
    servaddr.sin_family = AF_INET;
    servaddr.sin_addr.s_addr = INADDR_ANY;
    servaddr.sin_port = htons(port);

    /* 3. Bind socket */
    if (bind(sockfd, (struct sockaddr*) &servaddr, sizeof(servaddr)) < 0) { perror("bind"); return 1; }
    struct sockaddr_in peeraddr{};

    /* 4. Handshake variables */
    packet received_pkt{};
    packet syn_ack{};
    uint8_t stdin_buf[MAX_PAYLOAD];
    bool stdin_eof = false;
    ConnectionState state = WAITING;
    uint32_t my_seq = 0;
    uint32_t peer_seq = 0;
    uint32_t expected_seq = 0;
    auto last_syn_time = std::chrono::steady_clock::now();

    // save packets that arrive out of order
    std::map<uint32_t, packet> out_of_order;

    /* 4. sender sliding window */
    uint32_t send_base = 0;
    uint32_t next_seq = 0;
    std::deque<packet> unacked;
    auto last_ack_time = std::chrono::steady_clock::now();
    int duplicate_acks = 0;
    packet pending_pkt{};
    bool has_pending = false;



    /* 5. main loop */
    while (1) {
        struct sockaddr_in senderaddr{};
        socklen_t sendersize = sizeof(senderaddr);
        int bytes_recvd = recvfrom(sockfd, &received_pkt, sizeof(received_pkt), 0, (struct sockaddr*) &senderaddr, &sendersize);

        if (bytes_recvd < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                perror("recvfrom");
                return 1;
            }
        } else if (valid_packet(received_pkt, bytes_recvd)) {
            uint32_t seq = ntohl(received_pkt.seq);
            uint32_t ack = ntohl(received_pkt.ack);
            uint16_t length = ntohs(received_pkt.length);
            bool same_peer = senderaddr.sin_addr.s_addr == peeraddr.sin_addr.s_addr && senderaddr.sin_port == peeraddr.sin_port;

            // step 1 - syn from client
            if (state == WAITING && received_pkt.flags == FLAG_SYN) {
                peeraddr = senderaddr;
                peer_seq = seq;
                my_seq = random_seq();
                expected_seq = peer_seq + 1;
                send_base = my_seq + 1;
                next_seq = my_seq + 1;

                // step 2 - respond with syn-ack
                syn_ack = make_packet(my_seq, peer_seq + 1, FLAG_SYN | FLAG_ACK);
                send_packet(sockfd, peeraddr, syn_ack);
                last_syn_time = std::chrono::steady_clock::now();
                state = SYN_RECEIVED;
            } else if (state == SYN_RECEIVED && same_peer) {
                // onlyy accept packets from our client
                // step 3 - receive final ack
                if ((received_pkt.flags & FLAG_ACK) && !(received_pkt.flags & FLAG_SYN) && ack == my_seq + 1 && seq == peer_seq + 1) {
                    state = CONNECTED;
                    // fprintf(stderr, "Handshake complete!\n");
                } else if (received_pkt.flags == FLAG_SYN && seq == peer_seq) {
                    // Client retransmitted SYN
                    send_packet(sockfd, peeraddr, syn_ack);
                    last_syn_time = std::chrono::steady_clock::now();
                }
            } else if (state == CONNECTED && same_peer && received_pkt.flags == FLAG_SYN && seq == peer_seq) {
                // client might have resent its syn
                send_packet(sockfd, peeraddr, syn_ack);
            }

            if (state == CONNECTED && same_peer && !(received_pkt.flags & FLAG_SYN)) {
                // handle acknowledgements for our data
                if (received_pkt.flags & FLAG_ACK) {
                    if (ack > send_base && ack <= next_seq) {
                        send_base = ack;
                        duplicate_acks = 0;
                        last_ack_time = std::chrono::steady_clock::now();

                        while (!unacked.empty()) {
                            packet& oldest = unacked.front();
                            uint32_t start = ntohl(oldest.seq);
                            uint16_t size = ntohs(oldest.length);

                            if (start + size <= ack) {
                                unacked.pop_front();
                            } else {
                                // ack ind a middle of packet
                                if (start < ack) {
                                    uint16_t skip = ack - start;
                                    memmove(oldest.payload, oldest.payload + skip, size - skip);
                                    oldest.seq = htonl(ack);
                                    oldest.length = htons(size - skip);
                                }
                                break;
                            }
                        }
                    } else if (ack == send_base && !unacked.empty()) {
                        duplicate_acks++;
                        if (duplicate_acks == DUP_ACKS) {
                            send_packet(sockfd, peeraddr, unacked.front());
                        }
                    }
                }

                // payload is valid even if the ack flag is not set
                if (length > 0) {
                    if (seq == expected_seq) {
                        fwrite(received_pkt.payload, 1, length, stdout);
                        fflush(stdout);
                        expected_seq += length;

                        while (true) {
                            auto it = out_of_order.find(expected_seq);
                            if (it == out_of_order.end()) {
                                break;
                            }
                            packet& buffered = it->second;
                            uint16_t size = ntohs(buffered.length);
                            fwrite(buffered.payload, 1, size, stdout);
                            fflush(stdout);
                            expected_seq += size;
                            out_of_order.erase(it);
                        }
                    } else if (seq > expected_seq && seq - expected_seq < MAX_WINDOW) {
                        out_of_order[seq] = received_pkt;
                    } else if (seq < expected_seq && seq + length > expected_seq) {
                        // this packet overlaps data we already wrote
                        uint16_t skip = expected_seq - seq;
                        fwrite(received_pkt.payload + skip, 1, length - skip, stdout);
                        fflush(stdout);
                        expected_seq += length - skip;

                        while (true) {
                            auto it = out_of_order.find(expected_seq);
                            if (it == out_of_order.end()) break;
                            uint16_t size = ntohs(it->second.length);
                            fwrite(it->second.payload, 1, size, stdout);
                            fflush(stdout);
                            expected_seq += size;
                            out_of_order.erase(it);
                        }
                    }

                    packet data_ack = make_packet(next_seq, expected_seq, FLAG_ACK);
                    send_packet(sockfd, peeraddr, data_ack);
                }
            }
        }

        /* 6. send data if window has space */
        if (state == CONNECTED && !stdin_eof) {
            uint32_t outstanding = next_seq - send_base;
            uint32_t available = outstanding < MAX_WINDOW ? MAX_WINDOW - outstanding : 0;

            if (has_pending) {
                pending_pkt.ack = htonl(expected_seq);
                if (send_packet(sockfd, peeraddr, pending_pkt)) {
                    if (unacked.empty()) {
                         last_ack_time = std::chrono::steady_clock::now();
                    }
                    unacked.push_back(pending_pkt);
                    next_seq += ntohs(pending_pkt.length);
                    has_pending = false;
                }
            } else if (available > 0) {
                int bytes_to_read = std::min((uint32_t)MAX_PAYLOAD, available);
                int stdin_recd = read(STDIN_FILENO, stdin_buf, bytes_to_read);

                if (stdin_recd < 0) {
                    if (errno != EAGAIN && errno != EWOULDBLOCK) {
                        perror("read");
                        return 1;
                    }
                } else if (stdin_recd == 0) {
                    stdin_eof = true;
                } else {
                    packet data_pkt = make_packet(next_seq, expected_seq, FLAG_ACK, stdin_buf, stdin_recd);
                    if (send_packet(sockfd, peeraddr, data_pkt)) {
                        if (unacked.empty()) {
                            last_ack_time = std::chrono::steady_clock::now();
                        }
                        unacked.push_back(data_pkt);
                        next_seq += stdin_recd;
                    } else {
                        pending_pkt = data_pkt;
                        has_pending = true;
                    }
                }
            }
        }

        /* retransmit synack if necessary */
        if (state == SYN_RECEIVED) {
            auto now = std::chrono::steady_clock::now();
            if (now - last_syn_time >= std::chrono::seconds(1)) {
                send_packet(sockfd, peeraddr, syn_ack);
                last_syn_time = now;
            }
        }

        if (state == CONNECTED && !unacked.empty()) {
            auto now = std::chrono::steady_clock::now();
            if (now - last_ack_time >= std::chrono::seconds(RETRANSMISSION_TIME)) {
                send_packet(sockfd, peeraddr, unacked.front());
                last_ack_time = now;
            }
        }
    }
    //close and exit with status 0
    close(sockfd);
    return 0;
}
