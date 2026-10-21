/*
 * sha256.h - small FIPS 180-4 SHA-256 for salted password storage.
 */
#ifndef TIBIAESP_SHA256_H
#define TIBIAESP_SHA256_H

#include <stddef.h>
#include <stdint.h>

struct Sha256 {
    uint32_t state[8];
    uint64_t length;            /* message bytes so far */
    uint8_t  block[64];
    unsigned used;
};

void sha256_init(Sha256* h);
void sha256_update(Sha256* h, const void* data, size_t len);
void sha256_final(Sha256* h, uint8_t digest[32]);

/* digest of data as 64 lowercase hex characters plus NUL */
void sha256_hex(const void* data, size_t len, char out[65]);

#endif /* TIBIAESP_SHA256_H */
