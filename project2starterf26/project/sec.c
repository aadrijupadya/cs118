#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include "constsSecurity.h"
#include "io.h"
#include "security.h"

int state_sec = 0;              // Current state for handshake
uint8_t nonce[NONCE_SIZE];      // Store generated nonce to verify signature
uint8_t peer_nonce[NONCE_SIZE]; // Store peer's nonce to sign
static int keys_derived = 0; //flag to avoid regenerating keys multiple times 

static void write_u16_be(uint8_t* dst, uint16_t val) {
    uint16_t net = htons(val);
    memcpy(dst, &net, sizeof(net));
}

static uint16_t read_u16_be(const uint8_t* src) {
    uint16_t net;
    memcpy(&net, src, sizeof(net));
    return ntohs(net);
}

static size_t put_tlv(uint8_t* dst, uint8_t type, const uint8_t* val, uint16_t len) {
    dst[0] = type;
    write_u16_be(dst + 1, len);
    if (len > 0 && val != NULL) {
        memcpy(dst + 3, val, len);
    }
    return 3 + (size_t)len;
}

// Reads TLV at *off; returns 1 on valid bounds, 0 if truncated.
static int get_tlv(const uint8_t* buf, size_t buf_len, size_t* off,
                   uint8_t* out_type, const uint8_t** out_val, uint16_t* out_len) {
    if (*off + 3 > buf_len) {
        return 0;
    }
    uint8_t type = buf[*off];
    uint16_t len = read_u16_be(buf + *off + 1);
    if (*off + 3 + (size_t)len > buf_len) {
        return 0;
    }
    *out_type = type;
    *out_val = buf + *off + 3;
    *out_len = len;
    *off += 3 + (size_t)len;
    return 1;
}

static void ensure_session_keys(void) {
    if (!keys_derived) {
        derive_secret();
        derive_keys();
        keys_derived = 1;
    }
}

static void compute_iv_cipher_hmac(const uint8_t* iv, size_t iv_len,
                                   const uint8_t* cipher, size_t cip_len,
                                   uint8_t out_mac[MAC_SIZE]) {
    size_t auth_len = iv_len + cip_len;
    uint8_t auth_buf[auth_len];
    memcpy(auth_buf, iv, iv_len);
    memcpy(auth_buf + iv_len, cipher, cip_len);
    hmac(auth_buf, auth_len, out_mac);
}

void init_sec(int initial_state) {
    state_sec = initial_state;
    keys_derived = 0;
    init_io();

    if (state_sec == CLIENT_CLIENT_HELLO_SEND) {
        generate_private_key();
        derive_public_key();
        derive_self_signed_certificate();
        load_ca_public_key("ca_public_key.bin");
    } else if (state_sec == SERVER_CLIENT_HELLO_AWAIT) {
        load_certificate("server_cert.bin");
        load_private_key("server_key.bin");
        derive_public_key();
    }

    generate_nonce(nonce, NONCE_SIZE);
}

ssize_t input_sec(uint8_t* buf, size_t max_length) {
    switch (state_sec) {
    case CLIENT_CLIENT_HELLO_SEND: {
        print_security("SEND CLIENT HELLO");
        uint16_t inner_len = (uint16_t)(3 + NONCE_SIZE);
        size_t total_len = 3 + (size_t)inner_len;
        if (max_length < total_len) {
            return 0;
        }

        uint8_t inner[3 + NONCE_SIZE];
        put_tlv(inner, NONCE_CLIENT_HELLO, nonce, NONCE_SIZE);
        size_t written = put_tlv(buf, CLIENT_HELLO, inner, inner_len);

        state_sec = CLIENT_SERVER_HELLO_AWAIT;
        return (ssize_t)written;
    }

    case SERVER_SERVER_HELLO_SEND: {
        print_security("SEND SERVER HELLO");

        uint8_t sig_buf[256];
        size_t sig_len = sign(peer_nonce, NONCE_SIZE, sig_buf);

        uint16_t inner_len = (uint16_t)((3 + NONCE_SIZE) + cert_size + (3 + sig_len));
        size_t total_len = 3 + (size_t)inner_len;
        if (max_length < total_len) {
            return 0;
        }

        uint8_t inner[inner_len];
        size_t ioff = 0;
        ioff += put_tlv(inner + ioff, NONCE_SERVER_HELLO, nonce, NONCE_SIZE);
        memcpy(inner + ioff, certificate, cert_size);
        ioff += cert_size;
        ioff += put_tlv(inner + ioff, NONCE_SIGNATURE_SERVER_HELLO, sig_buf, (uint16_t)sig_len);

        size_t written = put_tlv(buf, SERVER_HELLO, inner, inner_len);
        state_sec = SERVER_KEY_EXCHANGE_REQUEST_AWAIT;
        return (ssize_t)written;
    }

    case CLIENT_KEY_EXCHANGE_REQUEST_SEND: {
        print_security("SEND KEY EXCHANGE REQUEST");
        ensure_session_keys();

        uint8_t sig[256];
        size_t sig_len = sign(peer_nonce, NONCE_SIZE, sig);

        uint16_t inner_len = (uint16_t)((3 + cert_size) + (3 + sig_len));
        size_t total_len = 3 + (size_t)inner_len;
        if (max_length < total_len) {
            return 0;
        }

        uint8_t inner[inner_len];
        size_t ioff = 0;
        memcpy(inner + ioff, certificate, cert_size); 
        ioff += cert_size;
        ioff += put_tlv(inner + ioff, NONCE_SIGNATURE_KEY_EXCHANGE_REQUEST, sig, (uint16_t)sig_len);

        size_t written = put_tlv(buf, KEY_EXCHANGE_REQUEST, inner, inner_len);
        state_sec = CLIENT_FINISHED_AWAIT;
        return (ssize_t)written;
    }

    case SERVER_FINISHED_SEND: {
        print_security("SEND FINISHED");
        if (max_length < 3) {
            return 0;
        }
        size_t written = put_tlv(buf, FINISHED, NULL, 0);
        state_sec = DATA_STATE;
        return (ssize_t)written;
    }

    case DATA_STATE: {
        // Reserve room for outer TLV header (3), IV TLV (19), padding block (16), and MAC TLV (35)
        const size_t overhead = 3 + (3 + IV_SIZE) + 16 + (3 + MAC_SIZE);
        if (max_length <= overhead) {
            return 0;
        }
        size_t max_pt = max_length - overhead;

        uint8_t pt[max_pt];
        ssize_t pt_read = input_io(pt, max_pt);
        if (pt_read <= 0) {
            return 0;
        }
        size_t stdin_size = (size_t)pt_read;

        uint8_t iv[IV_SIZE];
        uint8_t cipher[stdin_size + 16];
        size_t cip_size = encrypt_data(pt, stdin_size, iv, cipher);

        uint8_t mac_out[MAC_SIZE];
        compute_iv_cipher_hmac(iv, IV_SIZE, cipher, cip_size, mac_out);

        uint16_t inner_len = (uint16_t)((3 + IV_SIZE) + (3 + cip_size) + (3 + MAC_SIZE));
        size_t total_len = 3 + (size_t)inner_len;
        if (max_length < total_len) {
            return 0;
        }

        uint8_t inner[inner_len];
        size_t ioff = 0;
        ioff += put_tlv(inner + ioff, INITIALIZATION_VECTOR, iv, IV_SIZE);
        ioff += put_tlv(inner + ioff, CIPHERTEXT, cipher, (uint16_t)cip_size);
        ioff += put_tlv(inner + ioff, MESSAGE_AUTHENTICATION_CODE, mac_out, MAC_SIZE);

        size_t written = put_tlv(buf, DATA, inner, inner_len);
        fprintf(stderr, "SEND DATA PT %ld CT %lu\n", (long)stdin_size, (unsigned long)cip_size);
        return (ssize_t)written;
    }

    default:
        return 0;
    }
}

void output_sec(uint8_t* buf, size_t length) {
    if (length < 3) {
        return;
    }

    switch (state_sec) {
    case SERVER_CLIENT_HELLO_AWAIT: {
        if (buf[0] != CLIENT_HELLO) {
            exit(4);
        }

        size_t off = 0;
        uint8_t type = 0;
        const uint8_t* inner = NULL;
        uint16_t inner_len = 0;
        if (!get_tlv(buf, length, &off, &type, &inner, &inner_len) ||
            type != CLIENT_HELLO || inner_len != 3 + NONCE_SIZE) {
            return;
        }

        size_t ioff = 0;
        const uint8_t* nonce_val = NULL;
        uint16_t nonce_len = 0;
        if (!get_tlv(inner, inner_len, &ioff, &type, &nonce_val, &nonce_len) ||
            type != NONCE_CLIENT_HELLO || nonce_len != NONCE_SIZE) {
            return;
        }

        memcpy(peer_nonce, nonce_val, NONCE_SIZE);
        print_security("RECV CLIENT HELLO");
        state_sec = SERVER_SERVER_HELLO_SEND;
        break;
    }

    case CLIENT_SERVER_HELLO_AWAIT: {
        if (buf[0] != SERVER_HELLO) {
            exit(4);
        }

        size_t off = 0;
        uint8_t type = 0;
        const uint8_t* inner = NULL;
        uint16_t inner_len = 0;
        if (!get_tlv(buf, length, &off, &type, &inner, &inner_len) ||
            type != SERVER_HELLO) {
            return;
        }

        size_t ioff = 0;
        const uint8_t* srv_nonce = NULL;
        uint16_t srv_nonce_len = 0;
        if (!get_tlv(inner, inner_len, &ioff, &type, &srv_nonce, &srv_nonce_len) ||
            type != NONCE_SERVER_HELLO || srv_nonce_len != NONCE_SIZE) {
            return;
        }

        const uint8_t* cert_val = NULL;
        uint16_t cert_len = 0;
        if (!get_tlv(inner, inner_len, &ioff, &type, &cert_val, &cert_len) ||
            type != CERTIFICATE) {
            return;
        }

        size_t coff = 0;
        const uint8_t* pk_val = NULL;
        uint16_t pk_len = 0;
        const uint8_t* sig_val = NULL;
        uint16_t sig_len = 0;
        if (!get_tlv(cert_val, cert_len, &coff, &type, &pk_val, &pk_len) || type != PUBLIC_KEY ||
            !get_tlv(cert_val, cert_len, &coff, &type, &sig_val, &sig_len) || type != SIGNATURE) {
            return;
        }

        if (verify((uint8_t*)pk_val, pk_len, (uint8_t*)sig_val, sig_len, ec_ca_public_key) != 1) {
            exit(1);
        }

        if (ec_peer_public_key) {
            EVP_PKEY_free(ec_peer_public_key);
            ec_peer_public_key = NULL;
        }
        load_peer_public_key((uint8_t*)pk_val, pk_len);

        const uint8_t* nsig_val = NULL;
        uint16_t nsig_len = 0;
        if (!get_tlv(inner, inner_len, &ioff, &type, &nsig_val, &nsig_len) ||
            type != NONCE_SIGNATURE_SERVER_HELLO) {
            return;
        }

        if (verify(nonce, NONCE_SIZE, (uint8_t*)nsig_val, nsig_len, ec_peer_public_key) != 1) {
            exit(2);
        }

        memcpy(peer_nonce, srv_nonce, NONCE_SIZE);
        print_security("RECV SERVER HELLO");
        state_sec = CLIENT_KEY_EXCHANGE_REQUEST_SEND;
        break;
    }

    case SERVER_KEY_EXCHANGE_REQUEST_AWAIT: {
        if (buf[0] != KEY_EXCHANGE_REQUEST) {
            exit(4);
        }

        size_t off = 0;
        uint8_t type = 0;
        const uint8_t* inner = NULL;
        uint16_t inner_len = 0;
        if (!get_tlv(buf, length, &off, &type, &inner, &inner_len) ||
            type != KEY_EXCHANGE_REQUEST) {
            return;
        }

        size_t ioff = 0;
        const uint8_t* cert_val = NULL;
        uint16_t cert_len = 0;
        if (!get_tlv(inner, inner_len, &ioff, &type, &cert_val, &cert_len) ||
            type != CERTIFICATE) {
            return;
        }

        size_t coff = 0;
        const uint8_t* pk_val = NULL;
        uint16_t pk_len = 0;
        const uint8_t* sig_val = NULL;
        uint16_t sig_len = 0;
        if (!get_tlv(cert_val, cert_len, &coff, &type, &pk_val, &pk_len) || type != PUBLIC_KEY ||
            !get_tlv(cert_val, cert_len, &coff, &type, &sig_val, &sig_len) || type != SIGNATURE) {
            return;
        }

        if (ec_peer_public_key) {
            EVP_PKEY_free(ec_peer_public_key);
            ec_peer_public_key = NULL;
        }
        load_peer_public_key((uint8_t*)pk_val, pk_len);
        if (ec_peer_public_key == NULL ||
            verify((uint8_t*)pk_val, pk_len, (uint8_t*)sig_val, sig_len, ec_peer_public_key) != 1) {
            exit(1);
        }

        const uint8_t* nsig_val = NULL;
        uint16_t nsig_len = 0;
        if (!get_tlv(inner, inner_len, &ioff, &type, &nsig_val, &nsig_len) ||
            type != NONCE_SIGNATURE_KEY_EXCHANGE_REQUEST) {
            return;
        }

        if (verify(nonce, NONCE_SIZE, (uint8_t*)nsig_val, nsig_len, ec_peer_public_key) != 1) {
            exit(2);
        }

        ensure_session_keys();
        print_security("RECV KEY EXCHANGE REQUEST");
        state_sec = SERVER_FINISHED_SEND;
        break;
    }

    case CLIENT_FINISHED_AWAIT: {
        if (buf[0] != FINISHED) {
            exit(4);
        }

        size_t off = 0;
        uint8_t type = 0;
        const uint8_t* val = NULL;
        uint16_t fin_len = 0;
        if (!get_tlv(buf, length, &off, &type, &val, &fin_len) ||
            type != FINISHED || fin_len != 0) {
            return;
        }

        print_security("RECV FINISHED");
        state_sec = DATA_STATE;
        break;
    }

    case DATA_STATE: {
        if (buf[0] != DATA) {
            exit(4);
        }

        size_t off = 0;
        uint8_t type = 0;
        const uint8_t* inner = NULL;
        uint16_t inner_len = 0;
        if (!get_tlv(buf, length, &off, &type, &inner, &inner_len) ||
            type != DATA) {
            return;
        }

        size_t ioff = 0;
        const uint8_t* iv_val = NULL;
        uint16_t iv_len = 0;
        const uint8_t* cip_val = NULL;
        uint16_t cip_len = 0;
        const uint8_t* mac_val = NULL;
        uint16_t mac_len = 0;

        if (!get_tlv(inner, inner_len, &ioff, &type, &iv_val, &iv_len) ||
            type != INITIALIZATION_VECTOR || iv_len != IV_SIZE) {
            return;
        }
        if (!get_tlv(inner, inner_len, &ioff, &type, &cip_val, &cip_len) ||
            type != CIPHERTEXT || cip_len == 0) {
            return;
        }
        if (!get_tlv(inner, inner_len, &ioff, &type, &mac_val, &mac_len) ||
            type != MESSAGE_AUTHENTICATION_CODE || mac_len != MAC_SIZE) {
            return;
        }

        uint8_t expected_mac[MAC_SIZE];
        compute_iv_cipher_hmac(iv_val, iv_len, cip_val, cip_len, expected_mac);
        if (memcmp(expected_mac, mac_val, MAC_SIZE) != 0) {
            exit(3);
        }

        uint8_t pt[cip_len];
        size_t pt_len = decrypt_cipher((uint8_t*)cip_val, cip_len,
                                       (uint8_t*)iv_val, pt);
        output_io(pt, pt_len);
        break;
    }

    default:
        break;
    }
}