/*
 * frame.h - the XTEA packet framing shared by the login and game protocol.
 *
 * Wire format of every encrypted Tibia 7.7 packet:
 *   u16 length of everything that follows
 *   XTEA( u16 payload length, payload, padding to a multiple of 8 )
 */
#ifndef TIBIAESP_FRAME_H
#define TIBIAESP_FRAME_H

#include <stdint.h>

#define FRAME_HEADER_BYTES  4           /* outer length + inner length */
#define FRAME_PADDING_BYTES 8           /* worst-case XTEA padding */

/* The payload must already sit at out + FRAME_HEADER_BYTES, with at least
 * FRAME_PADDING_BYTES free behind it. Encrypts in place, fills in the two
 * length fields and returns the total number of bytes to send. */
int frame_seal(uint8_t* out, int payload_len, const uint32_t key[4]);

/* Decrypts an incoming frame body (everything after the outer length) in
 * place. Returns the payload length and points *payload at it, or returns
 * -1 if the frame is malformed. */
int frame_open(uint8_t* body, int body_len, const uint32_t key[4], const uint8_t** payload);

#endif /* TIBIAESP_FRAME_H */
