/*
 * bignum.cpp - see bignum.h
 *
 * Modular exponentiation uses Montgomery multiplication (CIOS variant),
 * which only needs 32x32->64 bit multiplies and no division. A 1024-bit
 * exponent costs ~1500 Montgomery products: a few ms on a PC and well
 * under a second on an ESP32.
 */
#include "bignum.h"

#include <string.h>

void bn_zero(BigNum* a)
{
    memset(a->limb, 0, sizeof(a->limb));
}

void bn_set_u32(BigNum* a, uint32_t v)
{
    bn_zero(a);
    a->limb[0] = v;
}

int bn_from_decimal(BigNum* a, const char* s)
{
    bn_zero(a);
    if (s == 0 || *s == 0) {
        return 0;
    }
    for (; *s; ++s) {
        if (*s < '0' || *s > '9') {
            return 0;
        }
        /* a = a * 10 + digit */
        uint64_t carry = (uint64_t)(*s - '0');
        for (int i = 0; i < BN_LIMBS; ++i) {
            uint64_t t = (uint64_t)a->limb[i] * 10u + carry;
            a->limb[i] = (uint32_t)t;
            carry = t >> 32;
        }
        if (carry != 0) {
            return 0;               /* does not fit in 1024 bits */
        }
    }
    return 1;
}

void bn_from_bytes_be(BigNum* a, const uint8_t* buf, int len)
{
    bn_zero(a);
    if (len > BN_BYTES) {           /* keep the least significant bytes */
        buf += len - BN_BYTES;
        len = BN_BYTES;
    }
    for (int i = 0; i < len; ++i) {
        int pos = len - 1 - i;      /* byte index from the little end */
        a->limb[pos / 4] |= (uint32_t)buf[i] << ((pos % 4) * 8);
    }
}

void bn_to_bytes_be(const BigNum* a, uint8_t* buf, int len)
{
    for (int i = 0; i < len; ++i) {
        int pos = len - 1 - i;
        if (pos < BN_BYTES) {
            buf[i] = (uint8_t)(a->limb[pos / 4] >> ((pos % 4) * 8));
        } else {
            buf[i] = 0;
        }
    }
}

int bn_cmp(const BigNum* a, const BigNum* b)
{
    for (int i = BN_LIMBS - 1; i >= 0; --i) {
        if (a->limb[i] != b->limb[i]) {
            return (a->limb[i] < b->limb[i]) ? -1 : 1;
        }
    }
    return 0;
}

int bn_bit_length(const BigNum* a)
{
    for (int i = BN_LIMBS - 1; i >= 0; --i) {
        uint32_t v = a->limb[i];
        if (v != 0) {
            int bits = 0;
            while (v != 0) {
                ++bits;
                v >>= 1;
            }
            return i * 32 + bits;
        }
    }
    return 0;
}

uint32_t bn_sub(BigNum* r, const BigNum* a, const BigNum* b)
{
    uint64_t borrow = 0;
    for (int i = 0; i < BN_LIMBS; ++i) {
        uint64_t t = (uint64_t)a->limb[i] - (uint64_t)b->limb[i] - borrow;
        r->limb[i] = (uint32_t)t;
        borrow = (t >> 32) & 1u;    /* wrapped around => borrow */
    }
    return (uint32_t)borrow;
}

static int bn_get_bit(const BigNum* a, int bit)
{
    return (int)((a->limb[bit / 32] >> (bit % 32)) & 1u);
}

/* a = (a * 2) mod n, requires a < n */
static void bn_double_mod(BigNum* a, const BigNum* n)
{
    uint32_t carry = 0;
    for (int i = 0; i < BN_LIMBS; ++i) {
        uint32_t next = a->limb[i] >> 31;
        a->limb[i] = (a->limb[i] << 1) | carry;
        carry = next;
    }
    if (carry != 0 || bn_cmp(a, n) >= 0) {
        bn_sub(a, a, n);
    }
}

/* ---- Montgomery arithmetic ------------------------------------------- */

struct MontCtx {
    const BigNum* n;                /* odd modulus */
    uint32_t      n0inv;            /* -n^-1 mod 2^32 */
    BigNum        rr;               /* R^2 mod n, with R = 2^1024 */
};

static void mont_init(MontCtx* ctx, const BigNum* n)
{
    ctx->n = n;

    /* Newton iteration for the inverse of n mod 2^32: each step doubles the
     * number of correct bits, starting from 3 (n*n == 1 mod 8 for odd n). */
    uint32_t n0 = n->limb[0];
    uint32_t inv = n0;
    for (int i = 0; i < 5; ++i) {
        inv *= 2u - n0 * inv;
    }
    ctx->n0inv = 0u - inv;

    /* rr = 2^(2*1024) mod n, computed by doubling 1 2048 times. */
    bn_set_u32(&ctx->rr, 1);
    for (int i = 0; i < 2 * BN_LIMBS * 32; ++i) {
        bn_double_mod(&ctx->rr, n);
    }
}

/* r = a * b * R^-1 mod n (CIOS). Requires a, b < n. r may alias a or b. */
static void mont_mul(const MontCtx* ctx, BigNum* r, const BigNum* a, const BigNum* b)
{
    const uint32_t* n = ctx->n->limb;
    uint32_t t[BN_LIMBS + 2];
    memset(t, 0, sizeof(t));

    for (int i = 0; i < BN_LIMBS; ++i) {
        uint32_t bi = b->limb[i];
        uint64_t c = 0;
        uint64_t s;

        for (int j = 0; j < BN_LIMBS; ++j) {
            s = (uint64_t)t[j] + (uint64_t)a->limb[j] * bi + c;
            t[j] = (uint32_t)s;
            c = s >> 32;
        }
        s = (uint64_t)t[BN_LIMBS] + c;
        t[BN_LIMBS] = (uint32_t)s;
        t[BN_LIMBS + 1] = (uint32_t)(s >> 32);

        uint32_t m = t[0] * ctx->n0inv;
        s = (uint64_t)t[0] + (uint64_t)m * n[0];
        c = s >> 32;
        for (int j = 1; j < BN_LIMBS; ++j) {
            s = (uint64_t)t[j] + (uint64_t)m * n[j] + c;
            t[j - 1] = (uint32_t)s;
            c = s >> 32;
        }
        s = (uint64_t)t[BN_LIMBS] + c;
        t[BN_LIMBS - 1] = (uint32_t)s;
        t[BN_LIMBS] = t[BN_LIMBS + 1] + (uint32_t)(s >> 32);
    }

    /* t < 2n here; one conditional subtraction finishes the reduction. */
    memcpy(r->limb, t, BN_BYTES);
    if (t[BN_LIMBS] != 0 || bn_cmp(r, ctx->n) >= 0) {
        bn_sub(r, r, ctx->n);
    }
}

int bn_mod_exp(BigNum* r, const BigNum* base, const BigNum* exp, const BigNum* m)
{
    if ((m->limb[0] & 1u) == 0) {
        return 0;                   /* Montgomery needs an odd modulus */
    }

    static MontCtx s_cached_ctx;
    static BigNum  s_cached_mod;
    static int     s_cached_valid = 0;

    if (!s_cached_valid || bn_cmp(&s_cached_mod, m) != 0) {
        s_cached_mod = *m;
        mont_init(&s_cached_ctx, &s_cached_mod);
        s_cached_valid = 1;
    }
    const MontCtx* ctx = &s_cached_ctx;

    BigNum a = *base;
    if (bn_cmp(&a, m) >= 0) {
        bn_sub(&a, &a, m);          /* enough because base < 2*m */
    }

    BigNum one;
    bn_set_u32(&one, 1);

    BigNum am;                      /* base in Montgomery form */
    mont_mul(ctx, &am, &a, &ctx->rr);

    BigNum res;                     /* 1 in Montgomery form (= R mod n) */
    mont_mul(ctx, &res, &one, &ctx->rr);

    int bits = bn_bit_length(exp);
    if (bits > 64) {
        /* 4-bit fixed window exponentiation (~20% fewer mont_mul calls). */
        BigNum win[16];
        win[0] = res;
        win[1] = am;
        for (int i = 2; i < 16; ++i) {
            mont_mul(ctx, &win[i], &win[i - 1], &am);
        }
        int bit = bits - 1;
        while (bit >= 3) {
            uint32_t nib = ((uint32_t)bn_get_bit(exp, bit) << 3) |
                           ((uint32_t)bn_get_bit(exp, bit - 1) << 2) |
                           ((uint32_t)bn_get_bit(exp, bit - 2) << 1) |
                           (uint32_t)bn_get_bit(exp, bit - 3);
            mont_mul(ctx, &res, &res, &res);
            mont_mul(ctx, &res, &res, &res);
            mont_mul(ctx, &res, &res, &res);
            mont_mul(ctx, &res, &res, &res);
            if (nib != 0) {
                mont_mul(ctx, &res, &res, &win[nib]);
            }
            bit -= 4;
        }
        while (bit >= 0) {
            mont_mul(ctx, &res, &res, &res);
            if (bn_get_bit(exp, bit)) {
                mont_mul(ctx, &res, &res, &am);
            }
            --bit;
        }
    } else {
        /* Left-to-right binary exponentiation for small exponents. */
        for (int bit = bits - 1; bit >= 0; --bit) {
            mont_mul(ctx, &res, &res, &res);
            if (bn_get_bit(exp, bit)) {
                mont_mul(ctx, &res, &res, &am);
            }
        }
    }

    mont_mul(ctx, r, &res, &one);   /* back from Montgomery form */
    return 1;
}
