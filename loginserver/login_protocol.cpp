/*
 * login_protocol.cpp - see login_protocol.h
 */
#include "login_protocol.h"

#include "config.h"
#include "netmsg.h"
#include "rsa.h"
#include "xtea.h"

#include <stdio.h>
#include <string.h>

#define CLIENT_OPCODE_LOGIN             0x01
#define SERVER_OPCODE_LOGIN_ERROR       0x0A
#define SERVER_OPCODE_MOTD              0x14
#define SERVER_OPCODE_CHARACTER_LIST    0x64

#define XTEA_PADDING_BYTE               0x33

/* Space reserved in front of the payload for the two length headers, and
 * behind it for XTEA padding. */
#define FRAME_HEADER_BYTES              4
#define FRAME_PADDING_BYTES             8

static int parse_ipv4(const char* s, uint8_t out[4])
{
    unsigned a, b, c, d;
    if (sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) {
        return 0;
    }
    if (a > 255 || b > 255 || c > 255 || d > 255) {
        return 0;
    }
    out[0] = (uint8_t)a;
    out[1] = (uint8_t)b;
    out[2] = (uint8_t)c;
    out[3] = (uint8_t)d;
    return 1;
}

/* The payload was written at out + FRAME_HEADER_BYTES. Put the inner length
 * in front of it, pad, encrypt, and put the outer length in front of that. */
static int seal_response(uint8_t* out, int payload_len, const uint32_t key[4])
{
    uint8_t* inner = out + 2;
    int inner_len = 2 + payload_len;

    inner[0] = (uint8_t)payload_len;
    inner[1] = (uint8_t)(payload_len >> 8);
    while ((inner_len % 8) != 0) {
        inner[inner_len++] = XTEA_PADDING_BYTE;
    }
    xtea_encrypt(inner, inner_len, key);

    out[0] = (uint8_t)inner_len;
    out[1] = (uint8_t)(inner_len >> 8);
    return 2 + inner_len;
}

static void write_login_error(NetMsgWriter* w, const char* message)
{
    nmw_u8(w, SERVER_OPCODE_LOGIN_ERROR);
    nmw_string(w, message);
}

static void write_character_list(NetMsgWriter* w)
{
    char motd[256];
    snprintf(motd, sizeof(motd), "%d\n%s", MOTD_NUMBER, MOTD_TEXT);
    nmw_u8(w, SERVER_OPCODE_MOTD);
    nmw_string(w, motd);

    uint8_t ip[4];
    if (!parse_ipv4(GAME_IP, ip)) {
        memset(ip, 0, sizeof(ip));
    }

    nmw_u8(w, SERVER_OPCODE_CHARACTER_LIST);
    nmw_u8(w, 1);                           /* one character */
    nmw_string(w, TEST_CHARACTER_NAME);
    nmw_string(w, GAME_WORLD_NAME);
    nmw_bytes(w, ip, 4);                    /* network byte order */
    nmw_u16(w, GAME_PORT);
    nmw_u16(w, PREMIUM_DAYS);
}

int login_handle_packet(const uint8_t* in, int inlen,
                        uint8_t* out, int outcap,
                        const char* peer_ip)
{
    NetMsgReader r;
    nmr_init(&r, in, inlen);

    uint8_t opcode = nmr_u8(&r);
    if (r.error || opcode != CLIENT_OPCODE_LOGIN) {
        printf("[%s] unexpected opcode 0x%02X, dropping\n", peer_ip, (unsigned)opcode);
        return 0;
    }

    uint16_t client_os = nmr_u16(&r);
    uint16_t version = nmr_u16(&r);
    nmr_skip(&r, 12);                       /* .dat/.spr/.pic signatures */

    const uint8_t* encrypted = nmr_bytes(&r, RSA_BLOCK_SIZE);
    if (encrypted == 0) {
        printf("[%s] login packet too short (%d bytes), dropping\n", peer_ip, inlen);
        return 0;
    }

    uint8_t block[RSA_BLOCK_SIZE];
    memcpy(block, encrypted, RSA_BLOCK_SIZE);
    if (!rsa_decrypt(block)) {
        printf("[%s] RSA decryption failed: does the client use the key selected in config.h?\n", peer_ip);
        return 0;
    }

    NetMsgReader b;
    nmr_init(&b, block + 1, RSA_BLOCK_SIZE - 1);    /* skip the 0x00 byte */
    uint32_t key[4];
    key[0] = nmr_u32(&b);
    key[1] = nmr_u32(&b);
    key[2] = nmr_u32(&b);
    key[3] = nmr_u32(&b);
    uint32_t account = nmr_u32(&b);
    char password[64];
    int password_len = nmr_string(&b, password, sizeof(password));
    if (b.error || password_len < 0) {
        printf("[%s] malformed login block, dropping\n", peer_ip);
        return 0;
    }

    printf("[%s] login request: version %u, os %u, account %u, password \"%s\"\n",
           peer_ip, (unsigned)version, (unsigned)client_os, (unsigned)account, password);

    NetMsgWriter w;
    nmw_init(&w, out + FRAME_HEADER_BYTES, outcap - FRAME_HEADER_BYTES - FRAME_PADDING_BYTES);

    if (version < MIN_CLIENT_VERSION || version > MAX_CLIENT_VERSION) {
        printf("[%s] -> rejected: unsupported client version\n", peer_ip);
        write_login_error(&w, "Only clients with protocol 7.7 - 7.72 allowed!");
    } else if (account != TEST_ACCOUNT_NUMBER || strcmp(password, TEST_ACCOUNT_PASSWORD) != 0) {
        printf("[%s] -> rejected: wrong account number or password\n", peer_ip);
        write_login_error(&w, "Please enter a valid account number and password.");
    } else {
        printf("[%s] -> accepted, sending character list (%s @ %s, game server %s:%d)\n",
               peer_ip, TEST_CHARACTER_NAME, GAME_WORLD_NAME, GAME_IP, GAME_PORT);
        write_character_list(&w);
    }

    if (w.error) {
        printf("[%s] response does not fit in the output buffer, dropping\n", peer_ip);
        return 0;
    }
    return seal_response(out, w.len, key);
}
