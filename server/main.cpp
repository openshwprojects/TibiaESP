/*
 * main.cpp - TibiaESP server entry point (PC build).
 *
 * One process, one thread, one select() loop over both listeners and a fixed
 * player pool. That maps directly onto one FreeRTOS task on the ESP32 later.
 *
 *   tibiaesp              run the server
 *   tibiaesp --selftest   check the RSA, XTEA and framing code and exit
 */
#include "config.h"
#include "accounts.h"
#include "fluids.h"
#include "frame.h"
#include "game_session.h"
#include "login_protocol.h"
#include "monster_catalog.h"
#include "net.h"
#include "npc_catalog.h"
#include "rsa.h"
#include "spells.h"
#include "world_map.h"
#include "perf.h"
#include "player_store.h"
#include "houses.h"
#include "http_server.h"
#include "xtea.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Static so they do not land on a (small) task stack later on. */
static uint8_t g_login_out[MAX_LOGIN_PACKET_OUT];
static GameSession g_sessions[MAX_GAME_SESSIONS];
static GameWorld g_world;
static HttpServer g_http_server;

#define MAX_PENDING_LOGINS 32

struct PendingLogin {
    net_sock sock;
    int active;
    int game_overflow;      /* game socket that found the player pool full */
    int used;
    int expected;
    uint32_t deadline_ms;
    char peer_ip[32];
    uint8_t buffer[MAX_PACKET_IN + 2];
};

static PendingLogin g_pending_logins[MAX_PENDING_LOGINS];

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
        uint32_t t0 = perf_now_us();
        for (int i = 0; i < 20; ++i) {
            memcpy(block, original, sizeof(block));
            rsa_public_encrypt(block);
            rsa_decrypt(block);
        }
        printf("RSA round trip: OK (%u us per encrypt+decrypt)\n",
               (unsigned)((perf_now_us() - t0) / 20u));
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

    /* Immutable gameplay tables: account routing, normalized spell words,
     * authentic starter values and logical-fluid wire colours. */
    int account_tables_ok = 1;
    for (int i = 0; i < DEFAULT_ACCOUNT_COUNT; ++i) {
        uint32_t number = (uint32_t)(1234 + i);
        char password[16];
        snprintf(password, sizeof(password), "%u", (unsigned)number);
        const AccountRecord* account = account_authenticate(number, password);
        if (!account || account->player_index != i ||
            account->creature_id != 0x10000001u + (uint32_t)i ||
            account_authenticate(number, "wrong")) {
            account_tables_ok = 0;
        }
    }
    if (!account_tables_ok || account_authenticate(1238u, "1238")) {
        printf("account tables: FAILED\n");
        failed = 1;
    } else {
        printf("account tables: OK\n");
    }

    const SpellDefinition* light = spell_find("  UtEvO   LuX  ");
    const SpellDefinition* strong_light = spell_find("utevo gran lux");
    const SpellDefinition* heal = spell_find("EXURA");
    const SpellDefinition* strong_heal = spell_find("exura gran");
    if (!light || light->mana_cost != 20 || light->light_level != 6 ||
        light->duration_ms != 370000u ||
        !strong_light || strong_light->mana_cost != 60 ||
        strong_light->light_level != 8 || strong_light->duration_ms != 695000u ||
        !heal || heal->mana_cost != 25 || heal->power != 30 ||
        !strong_heal || strong_heal->mana_cost != 40 || strong_heal->power != 60 ||
        spell_find("exura gran extra")) {
        printf("spell tables: FAILED\n");
        failed = 1;
    } else {
        printf("spell tables: OK\n");
    }

    static const uint8_t expected_fluids[13] = {
        0, 1, 7, 3, 3, 2, 4, 3, 5, 6, 7, 2, 5
    };
    int fluid_tables_ok = fluid_wire_color(13) == 0;
    for (unsigned i = 0; i < sizeof(expected_fluids); ++i) {
        if (fluid_wire_color((uint8_t)i) != expected_fluids[i]) {
            fluid_tables_ok = 0;
        }
    }
    if (!fluid_tables_ok) {
        printf("fluid colour table: FAILED\n");
        failed = 1;
    } else {
        printf("fluid colour table: OK\n");
    }

    printf(failed ? "SELF TEST FAILED\n" : "SELF TEST PASSED\n");
    fflush(stdout);
    return failed;
}

static void pending_login_close(PendingLogin* login)
{
    if (!login->active) {
        return;
    }
    net_close(login->sock);
    login->sock = NET_INVALID_SOCK;
    login->active = 0;
}

static void pending_login_start(PendingLogin* login, net_sock sock,
                                const char* peer_ip)
{
    memset(login, 0, sizeof(*login));
    login->sock = sock;
    login->active = 1;
    login->deadline_ms = net_now_ms() + CLIENT_TIMEOUT_MS;
    snprintf(login->peer_ip, sizeof(login->peer_ip), "%s", peer_ip);
    printf("[%s] login connection\n", login->peer_ip);
}

static void pending_login_on_readable(PendingLogin* login)
{
    int capacity = (int)sizeof(login->buffer) - login->used;
    int received = net_recv_some(login->sock, login->buffer + login->used,
                                 capacity);
    if (received <= 0) {
        printf("[%s] connected but sent no complete packet\n",
               login->peer_ip);
        pending_login_close(login);
        return;
    }
    login->used += received;

    if (login->expected == 0 && login->used >= 2) {
        int len = login->buffer[0] | (login->buffer[1] << 8);
        if (len < 1 || len > MAX_PACKET_IN) {
            printf("[%s] bad packet length %d, dropping\n",
                   login->peer_ip, len);
            pending_login_close(login);
            return;
        }
        login->expected = len + 2;
    }
    if (login->expected == 0 || login->used < login->expected) {
        return;
    }

    int n = login->game_overflow
        ? game_login_waiting_list(login->buffer + 2, login->expected - 2,
                                  g_login_out, (int)sizeof(g_login_out),
                                  login->peer_ip)
        : login_handle_packet(login->buffer + 2, login->expected - 2,
                                g_login_out, (int)sizeof(g_login_out),
                                login->peer_ip);
    if (n > 0) {
        if (!net_send_all(login->sock, g_login_out, n,
                          CLIENT_SEND_TIMEOUT_MS)) {
            printf("[%s] send failed\n", login->peer_ip);
        }
    }
    pending_login_close(login);
}

static char g_stdout_buf[8192];

int main(int argc, char** argv)
{
    setvbuf(stdout, g_stdout_buf, _IOFBF, sizeof(g_stdout_buf));

    printf("TibiaESP server (Tibia 7.7 protocol)\n");

    if (!rsa_init()) {
        fprintf(stderr, "RSA key in rsa_keys.h could not be parsed\n");
        return 1;
    }

    if (argc > 1 && strcmp(argv[1], "--selftest") == 0) {
        return self_test();
    }

    const char* trace_env = getenv("TIBIAESP_TRACE");
    if (trace_env && trace_env[0]) {
        game_set_trace_logging(trace_env[0] != '0');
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
    /* Mutable state (accounts, characters, house owners) normally lives next
     * to the map; TIBIAESP_STATE_ROOT moves it elsewhere, e.g. so a test run
     * starts from fresh characters without touching the real save files. */
    const char* state_root = getenv("TIBIAESP_STATE_ROOT");
    if (!state_root || !state_root[0]) {
        state_root = loaded_map_root;
    } else {
        printf("Mutable state stored below %s\n", state_root);
    }
    accounts_init(state_root);
    player_store_init(state_root);
    if (!world_map_catalog_ready()) {
        fprintf(stderr,
                "Required original item catalogue is unavailable at "
                "%s/dat/objects.srv\n",
                loaded_map_root ? loaded_map_root : "(unset)");
        return 1;
    }
    if (!monster_catalog_init(loaded_map_root)) {
        fprintf(stderr, "Required original monster catalogue is unavailable: %s\n",
                monster_catalog_last_error());
        return 1;
    }
    printf("Monster catalogue indexed %u definitions from %s/mon\n",
           monster_catalog_count(), loaded_map_root);
    if (!monster_home_catalog_init(loaded_map_root)) {
        fprintf(stderr, "Required original Rookgaard monster homes are unavailable: %s\n",
                monster_catalog_last_error());
        return 1;
    }
    printf("Monster-home catalogue indexed %u Rookgaard homes from %s/dat/monster.db\n",
           monster_home_catalog_count(), loaded_map_root);
    if (!npc_catalog_init(loaded_map_root)) {
        fprintf(stderr, "Required original Rookgaard NPC catalogue is unavailable: %s\n",
                npc_catalog_last_error());
        return 1;
    }
    printf("NPC catalogue indexed %u Rookgaard definitions from %s/npc\n",
           npc_catalog_count(), loaded_map_root);
    houses_init_with_state(loaded_map_root, state_root);
    printf("House system indexed %d houses\n", houses_count());
    if (!game_world_init(&g_world, g_sessions, MAX_GAME_SESSIONS)) {
        fprintf(stderr,
                "Required original human or Rookgaard NPC world metadata is "
                "missing or invalid below %s\n",
                loaded_map_root ? loaded_map_root : "(unset)");
        return 1;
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
    printf("Test accounts 1234-1237 use matching passwords (Test, Test2, Test3, Test4)\n");
    printf("Clients are sent to %s:%d for the game world\n", GAME_IP, GAME_PORT);
    http_server_init(&g_http_server, &g_world, g_sessions, MAX_GAME_SESSIONS, HTTP_PORT);
    printf("Press Ctrl+C to stop.\n\n");

    for (int i = 0; i < MAX_PENDING_LOGINS; ++i) {
        g_pending_logins[i].sock = NET_INVALID_SOCK;
    }

    for (;;) {
        net_sock socks[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
        PendingLogin* selected_logins[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
        GameSession* selected_games[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
        int selected_http[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
        uint16_t generations[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
        int count = 0;
        socks[count] = login_listener;
        selected_logins[count] = 0; selected_games[count] = 0; selected_http[count] = -1; generations[count] = 0;
        count++;

        socks[count] = game_listener;
        selected_logins[count] = 0; selected_games[count] = 0; selected_http[count] = -1; generations[count] = 0;
        count++;

        net_sock http_l = http_server_listener(&g_http_server);
        int http_l_idx = -1;
        if (http_l != NET_INVALID_SOCK) {
            http_l_idx = count;
            socks[count] = http_l;
            selected_logins[count] = 0; selected_games[count] = 0; selected_http[count] = -1; generations[count] = 0;
            count++;
        }

        int timeout_ms = 1000;
        uint32_t before_select = net_now_ms();
        int world_timeout = game_world_timeout_ms(&g_world, before_select);
        if (world_timeout < timeout_ms) {
            timeout_ms = world_timeout;
        }
        for (int i = 0; i < MAX_PENDING_LOGINS; ++i) {
            PendingLogin* login = &g_pending_logins[i];
            if (!login->active) {
                continue;
            }
            socks[count] = login->sock;
            selected_logins[count] = login;
            selected_games[count] = 0;
            selected_http[count] = -1;
            generations[count] = 0;
            ++count;
            int login_timeout = (int32_t)(login->deadline_ms - before_select);
            if (login_timeout < 0) {
                login_timeout = 0;
            }
            if (login_timeout < timeout_ms) {
                timeout_ms = login_timeout;
            }
        }
        for (int i = 0; i < MAX_GAME_SESSIONS; ++i) {
            GameSession* session = &g_sessions[i];
            if (!session->active) {
                continue;
            }
            socks[count] = session->sock;
            selected_logins[count] = 0;
            selected_games[count] = session;
            selected_http[count] = -1;
            generations[count] = session->generation;
            ++count;
            int session_timeout = game_session_timeout_ms(session, before_select);
            if (session_timeout < timeout_ms) {
                timeout_ms = session_timeout;
            }
        }
        for (int i = 0; i < HTTP_SERVER_MAX_CLIENTS; ++i) {
            HttpClient* hc = &g_http_server.clients[i];
            if (!hc->active || hc->sock == NET_INVALID_SOCK) {
                continue;
            }
            socks[count] = hc->sock;
            selected_logins[count] = 0;
            selected_games[count] = 0;
            selected_http[count] = i;
            generations[count] = 0;
            ++count;
            int hc_timeout = (int32_t)(hc->deadline_ms - before_select);
            if (hc_timeout < 0) hc_timeout = 0;
            if (hc_timeout < timeout_ms) timeout_ms = hc_timeout;
        }

        fflush(stdout);
        uint8_t ready_flags[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
        int ready = net_select_ex(socks, count, timeout_ms, ready_flags);
        uint32_t perf_round_start = perf_now_us();
        if (ready < 0) {
            break;
        }

        if (ready > 0 && ready_flags[0]) {
            char peer_ip[32];
            net_sock client = net_accept(login_listener, peer_ip, (int)sizeof(peer_ip));
            if (client != NET_INVALID_SOCK) {
                net_set_recv_timeout(client, CLIENT_TIMEOUT_MS);
                PendingLogin* free_login = 0;
                for (int i = 0; i < MAX_PENDING_LOGINS; ++i) {
                    if (!g_pending_logins[i].active) {
                        free_login = &g_pending_logins[i];
                        break;
                    }
                }
                if (free_login) {
                    pending_login_start(free_login, client, peer_ip);
                } else {
                    printf("[%s] login connection rejected: pool full\n",
                           peer_ip);
                    net_close(client);
                }
            }
        }

        if (ready > 0 && ready_flags[1]) {
            char peer_ip[32];
            net_sock client = net_accept(game_listener, peer_ip, (int)sizeof(peer_ip));
            if (client != NET_INVALID_SOCK) {
                net_set_recv_timeout(client, CLIENT_TIMEOUT_MS);
                GameSession* free_session = 0;
                for (int i = 0; i < MAX_GAME_SESSIONS; ++i) {
                    if (!g_sessions[i].active) {
                        free_session = &g_sessions[i];
                        break;
                    }
                }
                PendingLogin* overflow = 0;
                for (int i = 0; !free_session && i < MAX_PENDING_LOGINS; ++i) {
                    if (!g_pending_logins[i].active) {
                        overflow = &g_pending_logins[i];
                        break;
                    }
                }
                if (free_session) {
                    game_session_start(free_session, client, peer_ip);
                } else if (overflow) {
                    /* read its login packet, then answer with the
                     * waiting list so the client retries by itself */
                    pending_login_start(overflow, client, peer_ip);
                    overflow->game_overflow = 1;
                } else {
                    printf("[%s] game connection rejected: player pool full\n", peer_ip);
                    net_close(client);
                }
            }
        }

        if (ready > 0 && http_l_idx >= 0 && ready_flags[http_l_idx]) {
            http_server_accept(&g_http_server);
        }

        /* Use the pre-select socket/generation snapshot: handlers may close
         * another session while broadcasting. */
        for (int i = 2; ready > 0 && i < count; ++i) {
            if (i == http_l_idx) {
                continue;
            }
            if (!ready_flags[i]) {
                continue;
            }
            if (selected_http[i] >= 0) {
                http_server_client_readable(&g_http_server, selected_http[i]);
            } else if (selected_logins[i] && selected_logins[i]->active &&
                selected_logins[i]->sock == socks[i]) {
                pending_login_on_readable(selected_logins[i]);
            } else if (selected_games[i]) {
                GameSession* session = selected_games[i];
                if (session->active && session->sock == socks[i] &&
                    session->generation == generations[i]) {
                    game_session_on_readable(session);
                }
            }
        }

        uint32_t now = net_now_ms();
        for (int i = 0; i < MAX_PENDING_LOGINS; ++i) {
            PendingLogin* login = &g_pending_logins[i];
            if (login->active &&
                (int32_t)(now - login->deadline_ms) >= 0) {
                printf("[%s] login packet timed out\n", login->peer_ip);
                pending_login_close(login);
            }
        }
        game_world_tick(&g_world, now);
        for (int i = 0; i < MAX_GAME_SESSIONS; ++i) {
            game_session_tick(&g_sessions[i], now);
        }
        game_world_flush(&g_world);
        perf_add(PERF_LOOP, perf_now_us() - perf_round_start);
        http_server_tick(&g_http_server, now);
    }

    for (int i = 0; i < MAX_GAME_SESSIONS; ++i) {
        game_session_close(&g_sessions[i]);
    }
    for (int i = 0; i < MAX_PENDING_LOGINS; ++i) {
        pending_login_close(&g_pending_logins[i]);
    }
    player_store_save_all(&g_world);
    net_close(login_listener);
    net_close(game_listener);
    http_server_shutdown(&g_http_server);
    net_shutdown();
    return 1;
}
