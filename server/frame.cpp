/*
 * frame.cpp - see frame.h
 */
#include "frame.h"

#include "xtea.h"

#define XTEA_PADDING_BYTE 0x33

int frame_seal(uint8_t* out, int payload_len, const uint32_t key[4])
{
    uint8_t* inner = out + 2;
    int inner_len = 2 + payload_len;

    inner[0] = (uint8_t)payload_len;
    inner[1] = (uint8_t)(payload_len >> 8);
    while ((inner_len % 8) != 0) {
        inner[inner_len++] = XTEA_PADDING_BYTE;
    }
    xtea_encrypt(inner, inner_len, key);

    out[0] = (uint8_t)inner_len;
    out[1] = (uint8_t)(inner_len >> 8);
    return 2 + inner_len;
}

int frame_open(uint8_t* body, int body_len, const uint32_t key[4], const uint8_t** payload)
{
    int enc_len = body_len & ~7;        /* XTEA works on whole 8-byte blocks */
    if (enc_len < 8) {
        return -1;
    }
    xtea_decrypt(body, enc_len, key);

    int payload_len = body[0] | (body[1] << 8);
    if (payload_len > enc_len - 2) {
        return -1;
    }
    *payload = body + 2;
    return payload_len;
}
