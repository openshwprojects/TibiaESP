/*
 * main.cpp - TibiaESP server entry point (PC build).
 *
 * One process, one thread, one select() loop over three sockets: the login
 * listener (7171), the game listener (7172) and the single active player.
 * That maps directly onto one FreeRTOS task on the ESP32 later.
 *
 *   tibiaesp              run the server
 *   tibiaesp --selftest   check the RSA, XTEA and framing code and exit
 */
#include "config.h"
#include "frame.h"
#include "game_session.h"
#include "login_protocol.h"
#include "net.h"
#include "rsa.h"
#include "world_map.h"
#include "xtea.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Static so they do not land on a (small) task stack later on. */
static uint8_t g_login_in[MAX_PACKET_IN];
static uint8_t g_login_out[MAX_LOGIN_PACKET_OUT];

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

    /* Frame round trip: seal a payload, open it again. */
    static const uint32_t key[4] = { 0x12345678u, 0x9ABCDEF0u, 0x0FEDCBA9u, 0x87654321u };
    uint8_t frame[64];
    const uint8_t payload[5] = { 0x65, 1, 2, 3, 4 };
    memcpy(frame + FRAME_HEADER_BYTES, payload, sizeof(payload));
    int total = frame_seal(frame, (int)sizeof(payload), key);
    const uint8_t* opened = 0;
    int opened_len = frame_open(frame + 2, total - 2, key, &opened);
    if (total != 2 + 8 || opened_len != (int)sizeof(payload) || memcmp(opened, payload, sizeof(payload)) != 0) {
        printf("frame round trip: FAILED\n");
        failed = 1;
    } else {
        printf("frame round trip: OK\n");
    }

    printf(failed ? "SELF TEST FAILED\n" : "SELF TEST PASSED\n");
    return failed;
}

static void serve_login_client(net_sock client, const char* peer_ip)
{
    uint8_t header[2];
    if (!net_recv_exact(client, header, 2)) {
        printf("[%s] connected but sent nothing\n", peer_ip);
        return;
    }

    int len = header[0] | (header[1] << 8);
    if (len < 1 || len > MAX_PACKET_IN) {
        printf("[%s] bad packet length %d, dropping\n", peer_ip, len);
        return;
    }
    if (!net_recv_exact(client, g_login_in, len)) {
        printf("[%s] packet truncated, dropping\n", peer_ip);
        return;
    }

    int n = login_handle_packet(g_login_in, len, g_login_out, (int)sizeof(g_login_out), peer_ip);
    if (n > 0) {
        if (!net_send_all(client, g_login_out, n)) {
            printf("[%s] send failed\n", peer_ip);
        }
    }
}

int main(int argc, char** argv)
{
    setvbuf(stdout, 0, _IONBF, 0);          /* log lines show up immediately */

    printf("TibiaESP server (Tibia 7.7 protocol)\n");

    if (!rsa_init()) {
        fprintf(stderr, "RSA key in rsa_keys.h could not be parsed\n");
        return 1;
    }

    if (argc > 1 && strcmp(argv[1], "--selftest") == 0) {
        return self_test();
    }

    const char* map_root = getenv("TIBIAESP_MAP_ROOT");
    const char* loaded_map_root = map_root;
    int map_loaded = 0;
    if (map_root && map_root[0]) {
        map_loaded = world_map_init(map_root, START_X, START_Y, GROUND_FLOOR);
    } else {
        loaded_map_root = WORLD_MAP_ROOT;
        map_loaded = world_map_init(loaded_map_root, START_X, START_Y,
                                    GROUND_FLOOR);
        if (!map_loaded) {
            loaded_map_root = WORLD_MAP_ROOT_FROM_SERVER;
            map_loaded = world_map_init(loaded_map_root, START_X, START_Y,
                                        GROUND_FLOOR);
        }
    }
    if (map_loaded) {
        printf("Original map loaded from %s\n", loaded_map_root);
    } else {
        printf("Original map unavailable; using endless grass fallback\n");
    }

    if (!net_init()) {
        return 1;
    }

    net_sock login_listener = net_listen(LOGIN_PORT);
    net_sock game_listener = net_listen(GAME_PORT);
    if (login_listener == NET_INVALID_SOCK || game_listener == NET_INVALID_SOCK) {
        net_close(login_listener);
        net_close(game_listener);
        net_shutdown();
        return 1;
    }

    printf("Login server on port %d, game server on port %d (all interfaces)\n", LOGIN_PORT, GAME_PORT);
    printf("Test account: %u / \"%s\", character %s @ %s\n",
           TEST_ACCOUNT_NUMBER, TEST_ACCOUNT_PASSWORD, TEST_CHARACTER_NAME, GAME_WORLD_NAME);
    printf("Clients are sent to %s:%d for the game world\n", GAME_IP, GAME_PORT);
    printf("Press Ctrl+C to stop.\n\n");

    GameSession session;
    game_session_init(&session);

    for (;;) {
        net_sock socks[3];
        int count = 0;
        socks[count++] = login_listener;
        socks[count++] = game_listener;
        net_sock player_sock = session.active ? session.sock : NET_INVALID_SOCK;
        if (session.active) {
            socks[count++] = player_sock;
        }

        int ready = net_select(socks, count, game_session_timeout_ms(&session, net_now_ms()));
        if (ready < 0) {
            break;
        }

        if (ready & 1) {
            char peer_ip[32];
            net_sock client = net_accept(login_listener, peer_ip, (int)sizeof(peer_ip));
            if (client != NET_INVALID_SOCK) {
                printf("[%s] login connection\n", peer_ip);
                net_set_recv_timeout(client, CLIENT_TIMEOUT_MS);
                serve_login_client(client, peer_ip);
                net_close(client);
            }
        }

        if (ready & 2) {
            char peer_ip[32];
            net_sock client = net_accept(game_listener, peer_ip, (int)sizeof(peer_ip));
            if (client != NET_INVALID_SOCK) {
                net_set_recv_timeout(client, CLIENT_TIMEOUT_MS);
                game_session_start(&session, client, peer_ip);
            }
        }

        /* Only read from the player socket select() actually reported. */
        if ((ready & 4) && session.active && session.sock == player_sock) {
            game_session_on_readable(&session);
        }

        game_session_tick(&session, net_now_ms());
    }

    game_session_close(&session);
    net_close(login_listener);
    net_close(game_listener);
    net_shutdown();
    return 1;
}
