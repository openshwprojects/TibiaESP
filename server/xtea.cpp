/*
 * xtea.cpp - see xtea.h
 */
#include "xtea.h"

#define XTEA_DELTA  0x9E3779B9u
#define XTEA_ROUNDS 32

static uint32_t rd32(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

void xtea_encrypt(uint8_t* buf, int len, const uint32_t key[4])
{
    uint32_t k0[XTEA_ROUNDS];
    uint32_t k1[XTEA_ROUNDS];
    uint32_t sum = 0;
    for (int i = 0; i < XTEA_ROUNDS; ++i) {
        k0[i] = sum + key[sum & 3];
        sum += XTEA_DELTA;
        k1[i] = sum + key[(sum >> 11) & 3];
    }
    for (int pos = 0; pos + 8 <= len; pos += 8) {
        uint32_t v0 = rd32(buf + pos);
        uint32_t v1 = rd32(buf + pos + 4);
        for (int i = 0; i < XTEA_ROUNDS; ++i) {
            v0 += (((v1 << 4) ^ (v1 >> 5)) + v1) ^ k0[i];
            v1 += (((v0 << 4) ^ (v0 >> 5)) + v0) ^ k1[i];
        }
        wr32(buf + pos, v0);
        wr32(buf + pos + 4, v1);
    }
}

void xtea_decrypt(uint8_t* buf, int len, const uint32_t key[4])
{
    uint32_t k0[XTEA_ROUNDS];
    uint32_t k1[XTEA_ROUNDS];
    uint32_t sum = (uint32_t)(XTEA_DELTA * XTEA_ROUNDS);
    for (int i = 0; i < XTEA_ROUNDS; ++i) {
        k1[i] = sum + key[(sum >> 11) & 3];
        sum -= XTEA_DELTA;
        k0[i] = sum + key[sum & 3];
    }
    for (int pos = 0; pos + 8 <= len; pos += 8) {
        uint32_t v0 = rd32(buf + pos);
        uint32_t v1 = rd32(buf + pos + 4);
        for (int i = 0; i < XTEA_ROUNDS; ++i) {
            v1 -= (((v0 << 4) ^ (v0 >> 5)) + v0) ^ k1[i];
            v0 -= (((v1 << 4) ^ (v1 >> 5)) + v1) ^ k0[i];
        }
        wr32(buf + pos, v0);
        wr32(buf + pos + 4, v1);
    }
}
