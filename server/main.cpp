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
#include "rookgaard_ai.h"
#include "save_queue.h"
#include "xtea.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

static volatile sig_atomic_t g_stop_requested = 0;

static void handle_stop_signal(int sig)
{
    (void)sig;
    g_stop_requested = 1;
}

#ifdef _WIN32
static BOOL WINAPI handle_console_ctrl(DWORD ctrl_type)
{
    (void)ctrl_type;
    g_stop_requested = 1;
    return TRUE;
}
#endif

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

    /* The long-running player-AI profiler must remain finite and retain
     * 64-bit aggregate totals.  This is deliberately a format/integrity
     * check rather than a timing benchmark: representative bot work needs a
     * live world and is covered by tools/profile_player_bots.py. */
    perf_reset();
    perf_add(PERF_PLAYER_BOT_AI, 250u);
    perf_add(PERF_PLAYER_BOT_PATHFIND, 125u);
    perf_add_bot_bfs(0xFFFFFFFFu, 1);
    perf_add_bot_bfs(0xFFFFFFFFu, 0);
    perf_add_bot_perception(0xFFFFFFFFu);
    perf_add_bot_perception(0xFFFFFFFFu);
    char perf_text[1400];
    int perf_length = perf_report(perf_text, (int)sizeof(perf_text));
    int perf_tables_ok = perf_length > 0 &&
        perf_length < (int)sizeof(perf_text) &&
        strstr(perf_text, "player bot AI") != 0 &&
        strstr(perf_text, "bot pathfinding") != 0 &&
        strstr(perf_text, "8589934590 nodes") != 0 &&
        strstr(perf_text, "8589934590 candidates") != 0 &&
        strstr(perf_text, "nan") == 0 && strstr(perf_text, "inf") == 0;
    if (!perf_tables_ok) {
        printf("player-bot profiler: FAILED\n");
        failed = 1;
    } else {
        printf("player-bot profiler: OK\n");
    }

    if (!game_world_index_selftest(&g_world, g_sessions, MAX_GAME_SESSIONS)) {
        printf("world index bitmasks: FAILED\n");
        failed = 1;
    } else {
        printf("world index bitmasks: OK\n");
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
    login->deadline_ms = net_now_ms() + CLIENT_TIMEOUT_MS * net_get_time_scale();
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

    int fresh_wipe = 0;
    int ai_rook = 0;
    uint32_t sim_speed = 1u;
    int perf_seconds = 0;
    const char* preset_mode = 0;
    const char* preset_city = "all";
    const char* restore_snapshot = 0;
    for (int a = 1; a < argc; ++a) {
        if (strcmp(argv[a], "--fresh-wipe") == 0 ||
            strcmp(argv[a], "--fresh-rook") == 0 ||
            strcmp(argv[a], "--fresh-world") == 0) {
            fresh_wipe = 1;
        } else if (strcmp(argv[a], "--ai-rook") == 0 ||
                   strcmp(argv[a], "--ai-world") == 0) {
            ai_rook = 1;
        } else if ((strcmp(argv[a], "--restore") == 0 ||
                    strcmp(argv[a], "--load-snapshot") == 0) && a + 1 < argc) {
            restore_snapshot = argv[++a];
        } else if (strncmp(argv[a], "--restore=", 10) == 0) {
            restore_snapshot = argv[a] + 10;
        } else if (strcmp(argv[a], "--preset") == 0 && a + 1 < argc) {
            preset_mode = argv[++a];
        } else if (strncmp(argv[a], "--preset=", 9) == 0) {
            preset_mode = argv[a] + 9;
        } else if (strcmp(argv[a], "--city") == 0 && a + 1 < argc) {
            preset_city = argv[++a];
        } else if (strncmp(argv[a], "--city=", 7) == 0) {
            preset_city = argv[a] + 7;
        } else if (strcmp(argv[a], "--sim-speed") == 0 && a + 1 < argc) {
            int parsed = atoi(argv[++a]);
            if (parsed >= 1 && parsed <= 100) sim_speed = (uint32_t)parsed;
        } else if (strncmp(argv[a], "--sim-speed=", 12) == 0) {
            int parsed = atoi(argv[a] + 12);
            if (parsed >= 1 && parsed <= 100) sim_speed = (uint32_t)parsed;
        } else if (strcmp(argv[a], "--perf-seconds") == 0 && a + 1 < argc) {
            int parsed = atoi(argv[++a]);
            if (parsed >= 1 && parsed <= 3600) perf_seconds = parsed;
        } else if (strncmp(argv[a], "--perf-seconds=", 15) == 0) {
            int parsed = atoi(argv[a] + 15);
            if (parsed >= 1 && parsed <= 3600) perf_seconds = parsed;
        }
    }
    if (perf_seconds <= 0) {
        const char* perf_env = getenv("TIBIAESP_PERF_SECONDS");
        if (perf_env && perf_env[0]) {
            int parsed = atoi(perf_env);
            if (parsed >= 1 && parsed <= 3600) perf_seconds = parsed;
        }
    }
    int perf_reset_each = 1;
    {
        const char* pr_env = getenv("TIBIAESP_PERF_RESET");
        if (pr_env && pr_env[0] == '0') perf_reset_each = 0;
    }
    if (sim_speed > 1u) {
        net_set_time_scale(sim_speed);
        printf("Simulation time scale set to %ux\n", (unsigned)net_get_time_scale());
    }

    signal(SIGINT, handle_stop_signal);
    signal(SIGTERM, handle_stop_signal);
#ifdef _WIN32
    SetConsoleCtrlHandler(handle_console_ctrl, TRUE);
#endif

    const char* trace_env = getenv("TIBIAESP_TRACE");
    if (trace_env && trace_env[0]) {
        game_set_trace_logging(trace_env[0] != '0');
    } else if (sim_speed > 5u) {
        game_set_trace_logging(0);
    }

    const char* bp_env = getenv("TIBIAESP_BOOT_PROFILE");
    int boot_prof = (bp_env && bp_env[0] && bp_env[0] != '0');
    uint32_t bp_t0 = boot_prof ? perf_now_us() : 0u;
    uint32_t bp_prev = bp_t0;
    #define BOOT_PROF_MARK(label) do { \
        if (boot_prof) { \
            uint32_t _now_us = perf_now_us(); \
            printf("[BOOT-PROF] %-24s dt=%6.1fms total=%6.1fms\n", (label), \
                   (double)(_now_us - bp_prev) / 1000.0, \
                   (double)(_now_us - bp_t0) / 1000.0); \
            fflush(stdout); \
            bp_prev = _now_us; \
        } \
    } while (0)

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
    BOOT_PROF_MARK("world_map_init");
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
    world_map_set_delta_root(state_root);
    ai_director_init(state_root);
    BOOT_PROF_MARK("accounts/store/ai_init");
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
    BOOT_PROF_MARK("monster_catalog_init");
    printf("Monster catalogue indexed %u definitions from %s/mon\n",
           monster_catalog_count(), loaded_map_root);
    if (!monster_home_catalog_init(loaded_map_root)) {
        fprintf(stderr, "Required original Rookgaard monster homes are unavailable: %s\n",
                monster_catalog_last_error());
        return 1;
    }
    BOOT_PROF_MARK("monster_home_cat_init");
    printf("Monster-home catalogue indexed %u Rookgaard homes from %s/dat/monster.db\n",
           monster_home_catalog_count(), loaded_map_root);
    if (!npc_catalog_init(loaded_map_root)) {
        fprintf(stderr, "Required original Rookgaard NPC catalogue is unavailable: %s\n",
                npc_catalog_last_error());
        return 1;
    }
    BOOT_PROF_MARK("npc_catalog_init");
    printf("NPC catalogue indexed %u Rookgaard definitions from %s/npc\n",
           npc_catalog_count(), loaded_map_root);
    houses_init_with_state(loaded_map_root, state_root);
    BOOT_PROF_MARK("houses_init");
    printf("House system indexed %d houses\n", houses_count());
    if (!game_world_init(&g_world, g_sessions, MAX_GAME_SESSIONS)) {
        fprintf(stderr,
                "Required original human or Rookgaard NPC world metadata is "
                "missing or invalid below %s\n",
                loaded_map_root ? loaded_map_root : "(unset)");
        return 1;
    }
    BOOT_PROF_MARK("game_world_init");

    if (!net_init()) {
        return 1;
    }

    if (restore_snapshot && restore_snapshot[0]) {
        if (!game_world_snapshot_restore(&g_world, restore_snapshot)) {
            fprintf(stderr, "Failed to restore snapshot '%s'\n", restore_snapshot);
            return 1;
        }
        BOOT_PROF_MARK("snapshot_restore");
    } else if (fresh_wipe) {
        ai_director_fresh_wipe_world_ex(&g_world, net_now_ms(),
                                        !(preset_mode && preset_mode[0]));
        BOOT_PROF_MARK("fresh_wipe_world");
    } else if (ai_rook && !(preset_mode && preset_mode[0])) {
        ai_director_enable_rookgaard_defaults(&g_world, 1);
    }
    if (preset_mode && preset_mode[0]) {
        ai_director_enable_rookgaard_defaults(&g_world, 0);
        ai_director_apply_preset(&g_world, preset_mode, preset_city, net_now_ms());
        BOOT_PROF_MARK("apply_preset");
        g_world.next_monster_home_tick_ms = 0u;
        AiDirectorConfig cfg_after;
        ai_director_get_config(&cfg_after);
        cfg_after.enabled = 1u;
        ai_director_set_config(&g_world, &cfg_after, net_now_ms());
        BOOT_PROF_MARK("director_set_cfg");
    }
    #undef BOOT_PROF_MARK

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

    uint32_t perf_dump_interval_us = perf_seconds > 0
        ? (uint32_t)perf_seconds * 1000000u : 0u;
    uint32_t last_perf_dump_us = perf_now_us();
    uint32_t last_stdout_flush_ms = net_now_ms();

    static net_sock socks[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
    static PendingLogin* selected_logins[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
    static GameSession* selected_games[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
    static int selected_http[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
    static uint16_t generations[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
    static uint8_t ready_flags[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];

    while (!g_stop_requested) {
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

        uint32_t before_select = net_now_ms();
        int timeout_ms = game_world_sessions_timeout_ms(&g_world, before_select);
        if (timeout_ms > 0) {
            int world_timeout = game_world_timeout_ms(&g_world, before_select);
            if (world_timeout < timeout_ms) {
                timeout_ms = world_timeout;
            }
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
        for (int pw = 0; pw < PLAYER_MASK_WORDS; ++pw) {
            uint64_t hmask = g_world.human_transport_mask.w[pw];
            while (hmask) {
                int bit = 0;
#if defined(__GNUC__) || defined(__clang__)
                bit = __builtin_ctzll(hmask);
#else
                uint64_t tmp = hmask;
                while ((tmp & 1u) == 0u) {
                    tmp >>= 1;
                    ++bit;
                }
#endif
                hmask &= hmask - 1u;
                int idx = (pw << 6) + bit;
                if (idx >= MAX_GAME_SESSIONS) {
                    continue;
                }
                GameSession* session = &g_sessions[idx];
                if (!session->active || session->is_bot ||
                    session->sock == NET_INVALID_SOCK) {
                    continue;
                }
                socks[count] = session->sock;
                selected_logins[count] = 0;
                selected_games[count] = session;
                selected_http[count] = -1;
                generations[count] = session->generation;
                ++count;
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

        if ((uint32_t)(before_select - last_stdout_flush_ms) >= 250u) {
            fflush(stdout);
            last_stdout_flush_ms = before_select;
        }
        int ready = net_select_ex(socks, count, timeout_ms, ready_flags);
        uint32_t perf_round_start = perf_now_us();
        if (g_stop_requested || ready < 0) {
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
                    if (!g_world.session_active_flag[i] && !g_sessions[i].active) {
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
        game_world_sessions_tick(&g_world, now);
        game_world_flush(&g_world);
        uint32_t perf_round_end = perf_now_us();
        perf_add(PERF_LOOP, perf_round_end - perf_round_start);
        http_server_tick(&g_http_server, now);
        if (perf_dump_interval_us != 0u &&
            (uint32_t)(perf_round_end - last_perf_dump_us) >= perf_dump_interval_us) {
            static char s_perf_dump_buf[4096];
            if (perf_report(s_perf_dump_buf, (int)sizeof(s_perf_dump_buf)) > 0) {
                printf("\n[PERF] %s\n", s_perf_dump_buf);
                fflush(stdout);
            }
            if (perf_reset_each) {
                perf_reset();
            }
            last_perf_dump_us = perf_now_us();
        }
    }

    printf("\n[SAVE] Server shutting down - saving world, characters, and houses...\n");
    ai_director_freeze_shutdown_state(&g_world);
    for (int i = 0; i < MAX_GAME_SESSIONS; ++i) {
        game_session_close(&g_sessions[i]);
    }
    for (int i = 0; i < MAX_PENDING_LOGINS; ++i) {
        pending_login_close(&g_pending_logins[i]);
    }
    int saved_chars = game_world_server_save(&g_world);
    save_queue_drain();
    printf("[SAVE] Server save complete (%d characters persisted).\n", saved_chars);
    fflush(stdout);
    net_close(login_listener);
    net_close(game_listener);
    http_server_shutdown(&g_http_server);
    net_shutdown();
    return g_stop_requested ? 0 : 1;
}
