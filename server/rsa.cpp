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

static BigNum g_n;
static BigNum g_d;
static int    g_ready = 0;

int rsa_init(void)
{
#ifdef RSA_USE_OTSERV_KEY
    const char* n = RSA_N_OTSERV;
    const char* d = RSA_D_OTSERV;
#else
    const char* n = RSA_N_CIPSOFT;
    const char* d = RSA_D_CIPSOFT;
#endif
    g_ready = 0;
    if (!bn_from_decimal(&g_n, n) || !bn_from_decimal(&g_d, d)) {
        return 0;
    }
    g_ready = 1;
    return 1;
}

int rsa_decrypt(uint8_t* block)
{
    if (!g_ready) {
        return 0;
    }
    BigNum c;
    BigNum m;
    bn_from_bytes_be(&c, block, RSA_BLOCK_SIZE);
    if (bn_cmp(&c, &g_n) >= 0) {
        return 0;                   /* cannot be a ciphertext for this key */
    }
    bn_mod_exp(&m, &c, &g_d, &g_n);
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
