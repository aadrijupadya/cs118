#pragma once

#include "consts.h"
#include <cstdint>
#include <sys/socket.h>
#include <netinet/in.h>

constexpr uint8_t FLAG_SYN = 0x01;
constexpr uint8_t FLAG_ACK = 0x02;

enum ConnectionState {WAITING, SYN_SENT, SYN_RECEIVED, CONNECTED};
//making sure default length is 0, since specified in spec that we might not always have data
packet make_packet(uint32_t seq, uint32_t ack, uint8_t flags, const uint8_t* data = nullptr, uint16_t length = 0); 

bool send_packet(int sockfd, const sockaddr_in& peer, const packet& pkt);

bool valid_packet(const packet &pkt, int bytes_recieved);

uint32_t random_seq();
