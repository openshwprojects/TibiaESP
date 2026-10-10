/*
 * main.cpp - TibiaESP login server entry point (PC build).
 *
 * Single threaded: accept a client, read its one login packet, answer,
 * close, repeat. That is all a Tibia login server has to do, and it keeps
 * the port to a single FreeRTOS task on the ESP32 trivial.
 *
 *   loginserver              run the server
 *   loginserver --selftest   check the RSA and XTEA code and exit
 */
#include "config.h"
#include "login_protocol.h"
#include "net.h"
#include "rsa.h"
#include "xtea.h"

#include <stdio.h>
#include <string.h>

/* Static so they do not land on a (small) task stack later on. */
static uint8_t g_in[LOGIN_MAX_PACKET];
static uint8_t g_out[LOGIN_MAX_PACKET];

static int self_test(void)
{
    int failed = 0;

    /* RSA: encrypt with the public exponent, decrypt with the private one. */
    uint8_t block[RSA_BLOCK_SIZE];
    uint8_t original[RSA_BLOCK_SIZE];
    block[0] = 0;
    for (int i = 1; i < RSA_BLOCK_SIZE; ++i) {
        block[i] = (uint8_t)(i * 7 + 3);
    }
    memcpy(original, block, sizeof(original));
    if (!rsa_public_encrypt(block)) {
        printf("RSA encrypt: FAILED\n");
        failed = 1;
    } else if (memcmp(block, original, sizeof(block)) == 0) {
        printf("RSA encrypt: FAILED (output equals input)\n");
        failed = 1;
    } else if (!rsa_decrypt(block)) {
        printf("RSA decrypt: FAILED (bad padding byte)\n");
        failed = 1;
    } else if (memcmp(block, original, sizeof(block)) != 0) {
        printf("RSA decrypt: FAILED (plaintext mismatch)\n");
        failed = 1;
    } else {
        printf("RSA round trip: OK\n");
    }

    /* XTEA known answer: all-zero key and block -> DEE9D4D8 F7131ED9. */
    static const uint32_t zero_key[4] = { 0, 0, 0, 0 };
    static const uint8_t expected[8] = { 0xD8, 0xD4, 0xE9, 0xDE, 0xD9, 0x1E, 0x13, 0xF7 };
    uint8_t data[8];
    memset(data, 0, sizeof(data));
    xtea_encrypt(data, sizeof(data), zero_key);
    if (memcmp(data, expected, sizeof(data)) != 0) {
        printf("XTEA known answer: FAILED\n");
        failed = 1;
    } else {
        printf("XTEA known answer: OK\n");
    }

    /* XTEA round trip with a random-ish key. */
    static const uint32_t key[4] = { 0x12345678u, 0x9ABCDEF0u, 0x0FEDCBA9u, 0x87654321u };
    uint8_t msg[16];
    uint8_t copy[16];
    for (int i = 0; i < 16; ++i) {
        msg[i] = (uint8_t)(i * 13 + 1);
    }
    memcpy(copy, msg, sizeof(copy));
    xtea_encrypt(msg, sizeof(msg), key);
    xtea_decrypt(msg, sizeof(msg), key);
    if (memcmp(msg, copy, sizeof(msg)) != 0) {
        printf("XTEA round trip: FAILED\n");
        failed = 1;
    } else {
        printf("XTEA round trip: OK\n");
    }

    printf(failed ? "SELF TEST FAILED\n" : "SELF TEST PASSED\n");
    return failed;
}

static void serve_one_client(net_sock client, const char* peer_ip)
{
    uint8_t header[2];
    if (!net_recv_exact(client, header, 2)) {
        printf("[%s] connected but sent nothing\n", peer_ip);
        return;
    }

    int len = header[0] | (header[1] << 8);
    if (len < 1 || len > LOGIN_MAX_PACKET) {
        printf("[%s] bad packet length %d, dropping\n", peer_ip, len);
        return;
    }
    if (!net_recv_exact(client, g_in, len)) {
        printf("[%s] packet truncated, dropping\n", peer_ip);
        return;
    }

    int n = login_handle_packet(g_in, len, g_out, (int)sizeof(g_out), peer_ip);
    if (n > 0) {
        if (!net_send_all(client, g_out, n)) {
            printf("[%s] send failed\n", peer_ip);
        }
    }
}

int main(int argc, char** argv)
{
    setvbuf(stdout, 0, _IONBF, 0);          /* log lines show up immediately */

    printf("TibiaESP login server (Tibia 7.7 protocol)\n");

    if (!rsa_init()) {
        fprintf(stderr, "RSA key in rsa_keys.h could not be parsed\n");
        return 1;
    }

    if (argc > 1 && strcmp(argv[1], "--selftest") == 0) {
        return self_test();
    }

    if (!net_init()) {
        return 1;
    }

    net_sock listener = net_listen(LOGIN_PORT);
    if (listener == NET_INVALID_SOCK) {
        net_shutdown();
        return 1;
    }

    printf("Listening on port %d (all interfaces)\n", LOGIN_PORT);
    printf("Test account: %u / \"%s\"\n", TEST_ACCOUNT_NUMBER, TEST_ACCOUNT_PASSWORD);
    printf("Character list: %s @ %s -> game server %s:%d\n",
           TEST_CHARACTER_NAME, GAME_WORLD_NAME, GAME_IP, GAME_PORT);
    printf("Press Ctrl+C to stop.\n\n");

    for (;;) {
        char peer_ip[32];
        net_sock client = net_accept(listener, peer_ip, (int)sizeof(peer_ip));
        if (client == NET_INVALID_SOCK) {
            continue;
        }
        printf("[%s] connected\n", peer_ip);
        net_set_recv_timeout(client, CLIENT_TIMEOUT_MS);
        serve_one_client(client, peer_ip);
        net_close(client);
        printf("[%s] closed\n", peer_ip);
    }

    /* not reached */
    net_close(listener);
    net_shutdown();
    return 0;
}
