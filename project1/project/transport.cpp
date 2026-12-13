
#include "transport.h"

#include <cstring>
#include <cerrno>
#include <cstdio>
#include <random>



packet make_packet(uint32_t seq, uint32_t ack, uint8_t flags, const uint8_t* data, uint16_t length) {
    packet pkt{};
    
    //edge case handling if exceeds payload or null
    if (length > MAX_PAYLOAD || (length > 0 && data == nullptr)) {
        return pkt;
    }
    pkt.seq = htonl(seq);
    pkt.ack = htonl(ack);
    pkt.length = htons(length);
    pkt.flags = flags;
        
    if (length > 0) {
        std::memcpy(pkt.payload, data, length);
    }
    return pkt;
}

bool send_packet(int sockfd, const sockaddr_in& peer, const packet& pkt) {
    int packet_size = PACKET_HEADER_SIZE + ntohs(pkt.length); //how many bytes to send?

    int bytes_sent = sendto(sockfd, &pkt, packet_size, 0, (const struct sockaddr*) &peer, sizeof(peer));

    if (bytes_sent < 0) {
        return false;
    }

    return bytes_sent == packet_size;
}

bool valid_packet(const packet& pkt, int bytes_received) {
    if (bytes_received < (int)PACKET_HEADER_SIZE) { //is packet large enough to have header?
        return false;
    }

    int length = ntohs(pkt.length);

    if (length > MAX_PAYLOAD) { //payload too large?
        return false;
    }
    
    int expected_size = PACKET_HEADER_SIZE + length;

    return bytes_received == expected_size;
}


uint32_t random_seq() {
    static std::mt19937 generator(std::random_device{}());
    std::uniform_int_distribution<uint32_t> distribution(0, 0x7FFFFFFE);
    return distribution(generator);
}