/*
 * bignum.h - minimal fixed-size (1024-bit) unsigned big integer.
 *
 * Only what RSA decryption needs: decimal parsing, byte (de)serialisation,
 * compare/subtract and modular exponentiation (Montgomery, odd modulus).
 * No heap, no exceptions, plain C-style C++ so it drops onto an ESP32.
 */
#ifndef TIBIAESP_BIGNUM_H
#define TIBIAESP_BIGNUM_H

#include <stdint.h>

#define BN_LIMBS 32                 /* 32 limbs x 32 bits = 1024 bits */
#define BN_BYTES (BN_LIMBS * 4)

struct BigNum {
    uint32_t limb[BN_LIMBS];        /* limb[0] is the least significant */
};

void     bn_zero(BigNum* a);
void     bn_set_u32(BigNum* a, uint32_t v);

/* Parse a decimal string. Returns 1 on success, 0 on bad input/overflow. */
int      bn_from_decimal(BigNum* a, const char* s);

/* Big-endian byte conversion (buf[0] is the most significant byte). */
void     bn_from_bytes_be(BigNum* a, const uint8_t* buf, int len);
void     bn_to_bytes_be(const BigNum* a, uint8_t* buf, int len);

int      bn_cmp(const BigNum* a, const BigNum* b);      /* -1, 0, 1 */
int      bn_bit_length(const BigNum* a);

/* r = a - b (mod 2^1024). Returns the borrow (1 if a < b). r may alias a/b. */
uint32_t bn_sub(BigNum* r, const BigNum* a, const BigNum* b);

/* r = base ^ exp mod m.  m must be odd and base < 2*m.
 * Returns 1 on success, 0 if m is even. r may alias any input. */
int      bn_mod_exp(BigNum* r, const BigNum* base, const BigNum* exp, const BigNum* m);

#endif /* TIBIAESP_BIGNUM_H */
