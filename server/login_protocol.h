/*
 * login_protocol.h - the Tibia 7.7 login handshake, independent of sockets.
 *
 * Client -> server (one packet, 145 bytes after the u16 length header):
 *   u8   0x01            login opcode
 *   u16  client OS       (1 = Linux, 2 = Windows)
 *   u16  client version  (770 ... 772)
 *   u8   signatures[12]  .dat / .spr / .pic file signatures (ignored)
 *   u8   rsa[128]        RSA-1024 encrypted block:
 *          u8   0x00
 *          u32  xtea_key[4]
 *          u32  account number
 *          str  password (u16 length + chars)
 *          ...  random padding
 *
 * Server -> client (XTEA encrypted with the key from the block):
 *   u16  length of everything that follows
 *   XTEA( u16 payload length, payload, padding to a multiple of 8 )
 * where payload is either
 *   u8 0x0A, str error message                           (login refused)
 * or
 *   u8 0x14, str "motd number\nmotd text"                 (optional)
 *   u8 0x64, u8 count, count x { str name, str world, u8 ip[4], u16 port }
 *   u16 premium days
 */
#ifndef TIBIAESP_LOGIN_PROTOCOL_H
#define TIBIAESP_LOGIN_PROTOCOL_H

#include <stdint.h>

/* Handle one client packet (payload without the 2-byte length header).
 * Writes the complete encrypted reply, including its length header, to out
 * and returns its size. Returns 0 when the connection should just be
 * dropped without an answer. peer_ip is only used for log output. */
int login_handle_packet(const uint8_t* in, int inlen,
                        uint8_t* out, int outcap,
                        const char* peer_ip);

void login_set_game_ip(const char* ip);
const char* login_get_game_ip(void);

#endif /* TIBIAESP_LOGIN_PROTOCOL_H */
