/*
 * rsa.cpp - see rsa.h
 *
 * Textbook RSA: m = c^d mod n. The key strings live in the generated
 * rsa_keys.h (tools/gen_rsa_keys.py), config.h picks which pair is used.
 */
#include "rsa.h"

#include "bignum.h"
#include "config.h"
#include "rsa_keys.h"

#if defined(ESP_PLATFORM)
/* ESP32: mbedtls' modular exponentiation runs on the chip's RSA
 * accelerator, an order of magnitude faster than the portable code. */
#include <mbedtls/bignum.h>
#define RSA_HARDWARE 1
static int hw_init(const char* const crt[5]);
#endif

#include <string.h>

static BigNum g_n;
static BigNum g_d;
/* CRT parameters: p > q, dp = d mod (p-1), dq = d mod (q-1), qinv = q^-1 mod p */
static BigNum g_p;
static BigNum g_q;
static BigNum g_dp;
static BigNum g_dq;
static BigNum g_qinv;
static int    g_ready = 0;

int rsa_init(void)
{
#ifdef RSA_USE_OTSERV_KEY
    const char* n = RSA_N_OTSERV;
    const char* d = RSA_D_OTSERV;
    const char* crt[5] = { RSA_P_OTSERV, RSA_Q_OTSERV, RSA_DP_OTSERV,
                           RSA_DQ_OTSERV, RSA_QINV_OTSERV };
#else
    const char* n = RSA_N_CIPSOFT;
    const char* d = RSA_D_CIPSOFT;
    const char* crt[5] = { RSA_P_CIPSOFT, RSA_Q_CIPSOFT, RSA_DP_CIPSOFT,
                           RSA_DQ_CIPSOFT, RSA_QINV_CIPSOFT };
#endif
    g_ready = 0;
    if (!bn_from_decimal(&g_n, n) || !bn_from_decimal(&g_d, d) ||
        !bn_from_decimal(&g_p, crt[0]) || !bn_from_decimal(&g_q, crt[1]) ||
        !bn_from_decimal(&g_dp, crt[2]) || !bn_from_decimal(&g_dq, crt[3]) ||
        !bn_from_decimal(&g_qinv, crt[4])) {
        return 0;
    }
    g_ready = 1;
#ifdef RSA_HARDWARE
    hw_init(crt);
#endif
    return 1;
}

#ifdef RSA_HARDWARE
struct HwKey {
    mbedtls_mpi p, q, dp, dq, qinv, rrp, rrq;
    int ready;
};
static HwKey g_hw;

static int hw_init(const char* const crt[5])
{
    mbedtls_mpi* parts[5] = { &g_hw.p, &g_hw.q, &g_hw.dp, &g_hw.dq, &g_hw.qinv };
    for (int i = 0; i < 5; ++i) {
        mbedtls_mpi_init(parts[i]);
        if (mbedtls_mpi_read_string(parts[i], 10, crt[i]) != 0) {
            return 0;
        }
    }
    mbedtls_mpi_init(&g_hw.rrp);            /* filled by the first exp_mod */
    mbedtls_mpi_init(&g_hw.rrq);
    g_hw.ready = 1;
    return 1;
}

/* Same Garner recombination as the portable path below. */
static int hw_decrypt(uint8_t* block)
{
    mbedtls_mpi c, cp, cq, m1, m2, h;
    mbedtls_mpi* all[6] = { &c, &cp, &cq, &m1, &m2, &h };
    for (int i = 0; i < 6; ++i) mbedtls_mpi_init(all[i]);
    int ok =
        mbedtls_mpi_read_binary(&c, block, RSA_BLOCK_SIZE) == 0 &&
        mbedtls_mpi_mod_mpi(&cp, &c, &g_hw.p) == 0 &&
        mbedtls_mpi_mod_mpi(&cq, &c, &g_hw.q) == 0 &&
        mbedtls_mpi_exp_mod(&m1, &cp, &g_hw.dp, &g_hw.p, &g_hw.rrp) == 0 &&
        mbedtls_mpi_exp_mod(&m2, &cq, &g_hw.dq, &g_hw.q, &g_hw.rrq) == 0 &&
        mbedtls_mpi_sub_mpi(&h, &m1, &m2) == 0 &&
        mbedtls_mpi_mul_mpi(&h, &h, &g_hw.qinv) == 0 &&
        mbedtls_mpi_mod_mpi(&h, &h, &g_hw.p) == 0 &&     /* also fixes h < 0 */
        mbedtls_mpi_mul_mpi(&h, &h, &g_hw.q) == 0 &&
        mbedtls_mpi_add_mpi(&c, &m2, &h) == 0 &&
        mbedtls_mpi_write_binary(&c, block, RSA_BLOCK_SIZE) == 0;
    for (int i = 0; i < 6; ++i) mbedtls_mpi_free(all[i]);
    return ok;
}
#endif

int rsa_decrypt(uint8_t* block)
{
    if (!g_ready) {
        return 0;
    }
#ifdef RSA_HARDWARE
    if (g_hw.ready) {
        BigNum c;
        bn_from_bytes_be(&c, block, RSA_BLOCK_SIZE);
        if (bn_cmp(&c, &g_n) >= 0) {
            return 0;
        }
        uint8_t saved[RSA_BLOCK_SIZE];
        memcpy(saved, block, sizeof(saved));
        if (hw_decrypt(block)) {
            return block[0] == 0;
        }
        memcpy(block, saved, sizeof(saved));  /* fall back to software */
    }
#endif
    BigNum c;
    BigNum m;
    bn_from_bytes_be(&c, block, RSA_BLOCK_SIZE);
    if (bn_cmp(&c, &g_n) >= 0) {
        return 0;                   /* cannot be a ciphertext for this key */
    }
    /* Garner's CRT recombination: m1 = c^dp mod p, m2 = c^dq mod q,
     * h = qinv (m1 - m2) mod p, m = m2 + h q. Two 512-bit exponentiations
     * cost about a quarter of one 1024-bit exponentiation. */
    BigNum cp, cq, m1, m2, h;
    bn_mod(&cp, &c, &g_p);
    bn_mod(&cq, &c, &g_q);
    bn_mod_exp(&m1, &cp, &g_dp, &g_p);
    bn_mod_exp(&m2, &cq, &g_dq, &g_q);
    BigNum m2p;
    bn_mod(&m2p, &m2, &g_p);            /* q < p, so m2 < p already */
    if (bn_sub(&h, &m1, &m2p)) {
        uint32_t carry = 0;             /* h += p after a borrow */
        for (int i = 0; i < BN_LIMBS; ++i) {
            uint64_t s = (uint64_t)h.limb[i] + g_p.limb[i] + carry;
            h.limb[i] = (uint32_t)s;
            carry = (uint32_t)(s >> 32);
        }
    }
    bn_mod_mul(&h, &h, &g_qinv, &g_p);
    bn_mul_add_half(&m, &m2, &h, &g_q);
    bn_to_bytes_be(&m, block, RSA_BLOCK_SIZE);
    return block[0] == 0;
}

int rsa_public_encrypt(uint8_t* block)
{
    if (!g_ready) {
        return 0;
    }
    BigNum m;
    BigNum c;
    BigNum e;
    bn_from_bytes_be(&m, block, RSA_BLOCK_SIZE);
    if (bn_cmp(&m, &g_n) >= 0) {
        return 0;
    }
    bn_set_u32(&e, 65537u);
    bn_mod_exp(&c, &m, &e, &g_n);
    bn_to_bytes_be(&c, block, RSA_BLOCK_SIZE);
    return 1;
}
