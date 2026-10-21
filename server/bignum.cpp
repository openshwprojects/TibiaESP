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
    int           nl;               /* limbs the modulus uses */
    BigNum        rr;               /* R^2 mod n, with R = 2^(32*nl) */
};

static void mont_init(MontCtx* ctx, const BigNum* n)
{
    ctx->n = n;
    ctx->nl = (bn_bit_length(n) + 31) / 32;

    /* Newton iteration for the inverse of n mod 2^32: each step doubles the
     * number of correct bits, starting from 3 (n*n == 1 mod 8 for odd n). */
    uint32_t n0 = n->limb[0];
    uint32_t inv = n0;
    for (int i = 0; i < 5; ++i) {
        inv *= 2u - n0 * inv;
    }
    ctx->n0inv = 0u - inv;

    /* rr = R^2 mod n, computed by doubling 1 2*32*nl times. */
    bn_set_u32(&ctx->rr, 1);
    for (int i = 0; i < 2 * ctx->nl * 32; ++i) {
        bn_double_mod(&ctx->rr, n);
    }
}

/* r = a * b * R^-1 mod n (CIOS). Requires a, b < n. r may alias a or b. */
static void mont_mul(const MontCtx* ctx, BigNum* r, const BigNum* a, const BigNum* b)
{
    const uint32_t* n = ctx->n->limb;
    const int nl = ctx->nl;
    uint32_t t[BN_LIMBS + 2];
    memset(t, 0, sizeof(t));

    for (int i = 0; i < nl; ++i) {
        uint32_t bi = b->limb[i];
        uint64_t c = 0;
        uint64_t s;

        for (int j = 0; j < nl; ++j) {
            s = (uint64_t)t[j] + (uint64_t)a->limb[j] * bi + c;
            t[j] = (uint32_t)s;
            c = s >> 32;
        }
        s = (uint64_t)t[nl] + c;
        t[nl] = (uint32_t)s;
        t[nl + 1] = (uint32_t)(s >> 32);

        uint32_t m = t[0] * ctx->n0inv;
        s = (uint64_t)t[0] + (uint64_t)m * n[0];
        c = s >> 32;
        for (int j = 1; j < nl; ++j) {
            s = (uint64_t)t[j] + (uint64_t)m * n[j] + c;
            t[j - 1] = (uint32_t)s;
            c = s >> 32;
        }
        s = (uint64_t)t[nl] + c;
        t[nl - 1] = (uint32_t)s;
        t[nl] = t[nl + 1] + (uint32_t)(s >> 32);
    }

    /* t < 2n here; one conditional subtraction finishes the reduction. */
    uint32_t top = t[nl];
    memset(r->limb, 0, BN_BYTES);
    memcpy(r->limb, t, (size_t)nl * 4u);
    if (top != 0 || bn_cmp(r, ctx->n) >= 0) {
        bn_sub(r, r, ctx->n);
    }
}

/* CRT alternates between p and q, so a few moduli stay prepared. */
static const MontCtx* mont_context(const BigNum* m)
{
    enum { SLOTS = 4 };
    static MontCtx s_ctx[SLOTS];
    static BigNum  s_mod[SLOTS];
    static int     s_used = 0;
    static int     s_next = 0;
    for (int i = 0; i < s_used; ++i) {
        if (bn_cmp(&s_mod[i], m) == 0) {
            return &s_ctx[i];
        }
    }
    int slot = s_used < SLOTS ? s_used++ : s_next;
    s_next = (slot + 1) % SLOTS;
    s_mod[slot] = *m;
    mont_init(&s_ctx[slot], &s_mod[slot]);
    return &s_ctx[slot];
}

int bn_mod_mul(BigNum* r, const BigNum* a, const BigNum* b, const BigNum* m)
{
    if ((m->limb[0] & 1u) == 0) {
        return 0;
    }
    const MontCtx* ctx = mont_context(m);
    BigNum t;
    mont_mul(ctx, &t, a, b);            /* a*b*R^-1 */
    mont_mul(ctx, r, &t, &ctx->rr);     /* *R^2*R^-1 = a*b */
    return 1;
}

void bn_mul_add_half(BigNum* r, const BigNum* a, const BigNum* b, const BigNum* c)
{
    uint32_t t[BN_LIMBS];
    memcpy(t, a->limb, sizeof(t));
    for (int i = 0; i < BN_LIMBS / 2; ++i) {
        uint64_t carry = 0;
        for (int j = 0; j < BN_LIMBS / 2; ++j) {
            uint64_t s = (uint64_t)t[i + j] + (uint64_t)b->limb[i] * c->limb[j] + carry;
            t[i + j] = (uint32_t)s;
            carry = s >> 32;
        }
        for (int k = i + BN_LIMBS / 2; carry != 0 && k < BN_LIMBS; ++k) {
            uint64_t s = (uint64_t)t[k] + carry;
            t[k] = (uint32_t)s;
            carry = s >> 32;
        }
    }
    memcpy(r->limb, t, sizeof(t));
}

void bn_mod(BigNum* r, const BigNum* a, const BigNum* m)
{
    BigNum rem = *a;
    int shift = bn_bit_length(a) - bn_bit_length(m);
    for (; shift >= 0; --shift) {
        /* t = m << shift */
        BigNum t;
        bn_zero(&t);
        int words = shift / 32, bits = shift % 32;
        for (int i = BN_LIMBS - 1; i >= words; --i) {
            uint32_t v = m->limb[i - words] << bits;
            if (bits && i - words - 1 >= 0) {
                v |= m->limb[i - words - 1] >> (32 - bits);
            }
            t.limb[i] = v;
        }
        if (bn_cmp(&rem, &t) >= 0) {
            bn_sub(&rem, &rem, &t);
        }
    }
    *r = rem;
}

int bn_mod_exp(BigNum* r, const BigNum* base, const BigNum* exp, const BigNum* m)
{
    if ((m->limb[0] & 1u) == 0) {
        return 0;                   /* Montgomery needs an odd modulus */
    }

    const MontCtx* ctx = mont_context(m);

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
