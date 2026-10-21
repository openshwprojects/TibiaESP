/*
 * login_protocol.cpp - see login_protocol.h
 */
#include "login_protocol.h"

#include "accounts.h"
#include "config.h"
#include "frame.h"
#include "net.h"
#include "netmsg.h"
#include "rsa.h"

#include <stdio.h>
#include <string.h>

#define CLIENT_OPCODE_LOGIN             0x01
#define SERVER_OPCODE_LOGIN_ERROR       0x0A
#define SERVER_OPCODE_MOTD              0x14
#define SERVER_OPCODE_CHARACTER_LIST    0x64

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

static void write_login_error(NetMsgWriter* w, const char* message)
{
    nmw_u8(w, SERVER_OPCODE_LOGIN_ERROR);
    nmw_string(w, message);
}

static char g_custom_game_ip[64] = {0};

void login_set_game_ip(const char* ip)
{
    if (ip && ip[0]) {
        snprintf(g_custom_game_ip, sizeof(g_custom_game_ip), "%s", ip);
    }
}

const char* login_get_game_ip(void)
{
    return g_custom_game_ip[0] ? g_custom_game_ip : GAME_IP;
}

static void write_character_list(NetMsgWriter* w, const AccountRecord* account)
{
    char motd[256];
    snprintf(motd, sizeof(motd), "%d\n%s", MOTD_NUMBER, MOTD_TEXT);
    nmw_u8(w, SERVER_OPCODE_MOTD);
    nmw_string(w, motd);

    uint8_t ip[4];
    if (!parse_ipv4(login_get_game_ip(), ip)) {
        memset(ip, 0, sizeof(ip));
    }

    const AccountRecord* chars[16];
    int char_count = account_list_by_number(account->number, chars, 16);
    if (char_count <= 0) {
        chars[0] = account;
        char_count = 1;
    }

    nmw_u8(w, SERVER_OPCODE_CHARACTER_LIST);
    nmw_u8(w, (uint8_t)char_count);
    for (int i = 0; i < char_count; ++i) {
        nmw_string(w, chars[i]->character);
        nmw_string(w, GAME_WORLD_NAME);
        nmw_bytes(w, ip, 4);                /* network byte order */
        nmw_u16(w, GAME_PORT);
    }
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

    if (block[0] != 0) {
        /* a correctly encrypted block always starts with a zero byte */
        printf("[%s] RSA block does not start with 0x00, dropping\n", peer_ip);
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

    printf("[%s] login request: version %u, os %u, account %u\n",
           peer_ip, (unsigned)version, (unsigned)client_os, (unsigned)account);

    NetMsgWriter w;
    nmw_init(&w, out + FRAME_HEADER_BYTES, outcap - FRAME_HEADER_BYTES - FRAME_PADDING_BYTES);

    uint32_t now = net_now_ms();
    const char* blocked = login_guard_check(peer_ip, account, now);
    const AccountRecord* record = 0;
    if (version < MIN_CLIENT_VERSION || version > MAX_CLIENT_VERSION) {
        printf("[%s] -> rejected: unsupported client version\n", peer_ip);
        write_login_error(&w, "Only clients with protocol 7.7 - 7.72 allowed!");
    } else if (blocked) {
        printf("[%s] -> rejected: %s\n", peer_ip, blocked);
        write_login_error(&w, blocked);
    } else if ((record = account_authenticate(account, password)) == 0) {
        login_guard_result(peer_ip, account, 0, now);
        printf("[%s] -> rejected: wrong account number or password\n", peer_ip);
        write_login_error(&w, "Please enter a valid account number and password.");
    } else {
        login_guard_result(peer_ip, account, 1, now);
        printf("[%s] -> accepted, sending character list (%s @ %s, game server %s:%d)\n",
               peer_ip, record->character, GAME_WORLD_NAME, login_get_game_ip(), GAME_PORT);
        write_character_list(&w, record);
    }

    if (w.error) {
        printf("[%s] response does not fit in the output buffer, dropping\n", peer_ip);
        return 0;
    }
    return frame_seal(out, w.len, key);
}
