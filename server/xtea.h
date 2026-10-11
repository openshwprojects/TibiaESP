/*
 * xtea.h - XTEA block cipher as used by the Tibia protocol.
 *
 * Tibia encrypts every packet after the login handshake with XTEA in ECB
 * mode: 32 rounds, little-endian 32-bit words, delta 0x9E3779B9.
 */
#ifndef TIBIAESP_XTEA_H
#define TIBIAESP_XTEA_H

#include <stdint.h>

/* len must be a multiple of 8. Encryption/decryption happens in place. */
void xtea_encrypt(uint8_t* buf, int len, const uint32_t key[4]);
void xtea_decrypt(uint8_t* buf, int len, const uint32_t key[4]);

#endif /* TIBIAESP_XTEA_H */
