/*
 * rsa.h - RSA-1024 decryption of the Tibia login block.
 *
 * The 7.7 client encrypts a 128-byte block (XTEA key, account number,
 * password) with a 1024-bit public key compiled into Tibia.exe. We hold the
 * matching private key (see rsa_keys.h) and decrypt that block here.
 */
#ifndef TIBIAESP_RSA_H
#define TIBIAESP_RSA_H

#include <stdint.h>

#define RSA_BLOCK_SIZE 128

/* Parse the key selected in config.h. Returns 1 on success. */
int rsa_init(void);

/* Decrypt a 128-byte block in place. Returns 1 if the result looks valid
 * (first byte is 0x00, as the client always pads it), 0 otherwise. */
int rsa_decrypt(uint8_t* block);

/* Encrypt a 128-byte block in place with the public exponent 65537.
 * Only used by the self test; the real client does this itself. */
int rsa_public_encrypt(uint8_t* block);

#endif /* TIBIAESP_RSA_H */
