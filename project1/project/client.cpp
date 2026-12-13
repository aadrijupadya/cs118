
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
    /* 0. parse arguments */
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <hostname> <port>\n", argv[0]);
        return 1;
    }
    char* hostname = argv[1];
    int port = atoi(argv[2]);

    /* 1. create udp socket */
    int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sockfd < 0) { 
      perror("socket"); 
      return 1; 
   }

    // make socket nonblocking
    int flags = fcntl(sockfd, F_GETFL, 0);
    if (flags < 0 || fcntl(sockfd, F_SETFL, flags | O_NONBLOCK) < 0) { 
      perror("fcntl"); 
      return 1; 
   }

    // make stdin nonblocking too
    int stdin_flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    if (stdin_flags < 0 || fcntl(STDIN_FILENO, F_SETFL, stdin_flags | O_NONBLOCK) < 0) { 
      perror("fcntl"); 
      return 1; }
   

    /* 2. server address */
    struct sockaddr_in peeraddr{};
    peeraddr.sin_family = AF_INET;
    peeraddr.sin_port = htons(port);
    if (strcmp(hostname, "localhost") == 0) {
         peeraddr.sin_addr.s_addr = inet_addr("127.0.0.1");
      } else {
            peeraddr.sin_addr.s_addr = inet_addr(hostname);
      }

   if (peeraddr.sin_addr.s_addr == INADDR_NONE) {
      fprintf(stderr, "Invalid IPv4 address\n");
      return 1;
   }

   /* 4. handshake variables */
    packet received_pkt{};
    uint8_t stdin_buf[MAX_PAYLOAD];
    bool stdin_eof = false;
    ConnectionState state = SYN_SENT;
    uint32_t my_seq = random_seq();
    uint32_t peer_seq = 0;
    uint32_t expected_seq = 0;
    auto last_syn_time = std::chrono::steady_clock::now();

    // save packets that arrive out of order
    std::map<uint32_t, packet> out_of_order;

    /* 4. sender sliding window */
    uint32_t send_base = my_seq + 1;
    uint32_t next_seq = my_seq + 1;
    std::deque<packet> unacked;
    auto last_ack_time = std::chrono::steady_clock::now();
    int duplicate_acks = 0;
    packet pending_pkt{};
    bool has_pending = false;

    packet final_ack{};
    packet syn = make_packet(my_seq, 0, FLAG_SYN);
    send_packet(sockfd, peeraddr, syn);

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

            if (state == SYN_SENT && same_peer && received_pkt.flags == (FLAG_SYN | FLAG_ACK) && ack == my_seq + 1) {
                peer_seq = seq;
                expected_seq = peer_seq + 1;
                // send first stdin data with the final handshake ack
                int first_read = read(STDIN_FILENO, stdin_buf, MAX_PAYLOAD);
                if (first_read < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
                    perror("read");
                    return 1;
                }
                if (first_read < 0) first_read = 0;
                if (first_read == 0) {
                    // no data ready yet, use the normal empty ack
                    final_ack = make_packet(my_seq + 1, expected_seq, FLAG_ACK);
                    if (send_packet(sockfd, peeraddr, final_ack)) {
                        state = CONNECTED;
                    }
                } else {
                    final_ack = make_packet(my_seq + 1, expected_seq, FLAG_ACK, stdin_buf, first_read);
                    if (send_packet(sockfd, peeraddr, final_ack)) {
                        unacked.push_back(final_ack);
                        next_seq += first_read;
                        last_ack_time = std::chrono::steady_clock::now();
                    } else {
                        pending_pkt = final_ack;
                        has_pending = true;
                    }
                    state = CONNECTED;
                }
            } else if (state == CONNECTED && same_peer && received_pkt.flags == (FLAG_SYN | FLAG_ACK) && ack == my_seq + 1 && seq == peer_seq) {
                // server may have miss the final handsahke ack
                final_ack.ack = htonl(expected_seq);
                send_packet(sockfd, peeraddr, final_ack);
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
                                // an ack can also land in the middle of a packet
                                if (start < ack) {
                                    uint16_t skip = ack - start;
                                    memmove(oldest.payload, oldest.payload + skip, size - skip);
                                    oldest.seq = htonl(ack);
                                    oldest.length = htons(size - skip);
                                }
                                break;
                            }
                        }
                    } else if (ack == send_base && !unacked.empty() && length == 0) {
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

        //send data if window has space
        if (state == CONNECTED && !stdin_eof) {
            uint32_t outstanding = next_seq - send_base;
            uint32_t available = outstanding < MAX_WINDOW ? MAX_WINDOW - outstanding : 0;

            if (has_pending) {
                pending_pkt.ack = htonl(expected_seq);
                if (send_packet(sockfd, peeraddr, pending_pkt)) {
                    if (unacked.empty())  {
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
                        if (unacked.empty()) last_ack_time = std::chrono::steady_clock::now();
                        unacked.push_back(data_pkt);
                        next_seq += stdin_recd;
                    } else {
                        pending_pkt = data_pkt;
                        has_pending = true;
                    }
                }
            }
        }

        // retransmit syn if needed 
        if (state == SYN_SENT) {
            auto now = std::chrono::steady_clock::now();
            if (now - last_syn_time >= std::chrono::seconds(1)) {
                packet syn = make_packet(my_seq, 0, FLAG_SYN);
                send_packet(sockfd, peeraddr, syn);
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
