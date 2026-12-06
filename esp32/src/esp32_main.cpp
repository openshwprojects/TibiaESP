/*
 * esp32_main.cpp - TibiaESP server entry point for ESP32-S3.
 *
 * Runs the complete Tibia 7.7 Rookgaard server on an ESP32-S3 board with
 * 16MB Flash, 8MB PSRAM, Wi-Fi SoftAP and LittleFS storage.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <LittleFS.h>
#include <esp_task_wdt.h>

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
/* ESP-IDF has a perf.h of its own earlier on the include path. */
#include "../../server/perf.h"
#include "save_queue.h"
#include "player_store.h"
#include "houses.h"
#include "http_server.h"
#include "xtea.h"

#define MAX_PENDING_LOGINS 4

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

static uint8_t g_login_out[MAX_LOGIN_PACKET_OUT];
static GameSession* g_sessions = NULL;
static GameWorld* g_world = NULL;
static HttpServer g_http_server;
static PendingLogin g_pending_logins[MAX_PENDING_LOGINS];
static volatile int g_pending_serial_cmd = 0;
static volatile int g_wifi_ready = 0;
static uint32_t g_boot_map_ms = 0;
static uint32_t g_boot_mon_ms = 0;
static uint32_t g_boot_homes_ms = 0;
static uint32_t g_boot_npc_ms = 0;
static uint32_t g_boot_houses_ms = 0;
static uint32_t g_boot_world_ms = 0;
static uint32_t g_boot_total_ms = 0;

static void print_esp32_status();
static void run_esp32_benchmark();
static void start_load_test(int bots, int seconds);
static volatile int g_load_bots = 0;
static volatile int g_load_seconds = 0;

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

static void server_task(void* param)
{
    (void)param;
    printf("\n==================================================\n");
    printf("     TibiaESP Server (Tibia 7.7) for ESP32-S3     \n");
    printf("==================================================\n");

    if (!rsa_init()) {
        fprintf(stderr, "[ERROR] RSA key in rsa_keys.h could not be parsed\n");
        vTaskDelete(NULL);
        return;
    }

    g_sessions = (GameSession*)heap_caps_calloc(MAX_GAME_SESSIONS, sizeof(GameSession), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g_sessions) {
        g_sessions = (GameSession*)calloc(MAX_GAME_SESSIONS, sizeof(GameSession));
    }
    g_world = (GameWorld*)heap_caps_calloc(1, sizeof(GameWorld), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g_world) {
        g_world = (GameWorld*)calloc(1, sizeof(GameWorld));
    }
    if (!g_sessions || !g_world) {
        fprintf(stderr, "[ERROR] Failed to allocate sessions or world in PSRAM\n");
        vTaskDelete(NULL);
        return;
    }

    save_queue_init();
    const char* map_root = "/littlefs";
    uint32_t boot_t0 = millis();
    uint32_t step_t0 = boot_t0;
    printf("[MAP] Loading Rookgaard world from %s...\n", map_root);
    int map_loaded = world_map_init(map_root, START_X, START_Y, GROUND_FLOOR);
    g_boot_map_ms = millis() - step_t0;
    if (map_loaded) {
        printf("[MAP] Original map loaded successfully from %s (%u ms)\n",
               map_root, (unsigned)g_boot_map_ms);
    } else {
        printf("[MAP] Warning: Original map unavailable; using endless grass fallback\n");
    }
    accounts_init(map_root);
    player_store_init(map_root);

    if (!world_map_catalog_ready()) {
        fprintf(stderr, "[ERROR] Required item catalogue unavailable at %s/dat/objects.srv\n", map_root);
        vTaskDelete(NULL);
        return;
    }

    step_t0 = millis();
    if (!monster_catalog_init(map_root)) {
        fprintf(stderr, "[ERROR] Required monster catalogue unavailable: %s\n", monster_catalog_last_error());
        vTaskDelete(NULL);
        return;
    }
    g_boot_mon_ms = millis() - step_t0;
    printf("[MON] Monster catalogue indexed %u definitions from %s/mon (%u ms)\n",
           monster_catalog_count(), map_root, (unsigned)g_boot_mon_ms);

    step_t0 = millis();
    if (!monster_home_catalog_init(map_root)) {
        fprintf(stderr, "[ERROR] Required monster homes unavailable: %s\n", monster_catalog_last_error());
        vTaskDelete(NULL);
        return;
    }
    g_boot_homes_ms = millis() - step_t0;
    printf("[MON] Monster-home catalogue indexed %u homes from %s/dat/monster.db (%u ms)\n",
           monster_home_catalog_count(), map_root, (unsigned)g_boot_homes_ms);

    step_t0 = millis();
    if (!npc_catalog_init(map_root)) {
        fprintf(stderr, "[ERROR] Required NPC catalogue unavailable: %s\n", npc_catalog_last_error());
        vTaskDelete(NULL);
        return;
    }
    g_boot_npc_ms = millis() - step_t0;
    printf("[NPC] NPC catalogue indexed %u definitions from %s/npc (%u ms)\n",
           npc_catalog_count(), map_root, (unsigned)g_boot_npc_ms);

    step_t0 = millis();
    houses_init(map_root);
    g_boot_houses_ms = millis() - step_t0;
    printf("[HOUSE] House system indexed %d houses (%u ms)\n",
           houses_count(), (unsigned)g_boot_houses_ms);
    printf("[MOVEUSE] Indexed %d portals and %d coord rules\n",
           world_map_portal_count(), world_map_coord_rule_count());
    step_t0 = millis();
    if (!game_world_init(g_world, g_sessions, MAX_GAME_SESSIONS)) {
        fprintf(stderr, "[ERROR] Game world metadata init failed below %s\n", map_root);
        vTaskDelete(NULL);
        return;
    }
    g_boot_world_ms = millis() - step_t0;
    g_boot_total_ms = millis() - boot_t0;
    printf("[WORLD] Game world initialized (%u ms). Total boot load: %u ms | Free Heap: %u | Free PSRAM: %u\n",
           (unsigned)g_boot_world_ms, (unsigned)g_boot_total_ms,
           (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());

    /* setup() starts this task before Wi-Fi; the access point (and the
     * game IP handed out in the character list) must be up before
     * listening. */
    while (!g_wifi_ready) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (!net_init()) {
        fprintf(stderr, "[ERROR] net_init() failed\n");
        vTaskDelete(NULL);
        return;
    }

    net_sock login_listener = net_listen(LOGIN_PORT);
    net_sock game_listener = net_listen(GAME_PORT);
    if (login_listener == NET_INVALID_SOCK || game_listener == NET_INVALID_SOCK) {
        fprintf(stderr, "[ERROR] net_listen() failed on ports %d / %d\n", LOGIN_PORT, GAME_PORT);
        net_close(login_listener);
        net_close(game_listener);
        net_shutdown();
        vTaskDelete(NULL);
        return;
    }

    printf("\n>>> SERVER READY FOR CONNECTIONS <<<\n");
    printf("Login Port : %d\n", LOGIN_PORT);
    printf("Game Port  : %d\n", GAME_PORT);
    printf("Game IP    : %s\n", login_get_game_ip());
    printf("Test Accs  : 1234-1237 (passwords: Test, Test2, Test3, Test4)\n");
    http_server_init(&g_http_server, g_world, g_sessions, MAX_GAME_SESSIONS, HTTP_PORT);
    printf("Web Port   : %d\n\n", HTTP_PORT);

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

        int timeout_ms = g_pending_serial_cmd ? 0 : 100;
        uint32_t before_select = net_now_ms();
        int world_timeout = game_world_timeout_ms(g_world, before_select);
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
            int session_timeout = game_session_timeout_ms(session, before_select);
            if (session_timeout < timeout_ms) {
                timeout_ms = session_timeout;
            }
            if (session->is_bot) {
                continue;
            }
            socks[count] = session->sock;
            selected_logins[count] = 0;
            selected_games[count] = session;
            selected_http[count] = -1;
            generations[count] = session->generation;
            ++count;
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

        uint8_t ready_flags[3 + MAX_PENDING_LOGINS + MAX_GAME_SESSIONS + HTTP_SERVER_MAX_CLIENTS];
        int ready = net_select_ex(socks, count, timeout_ms, ready_flags);
        uint32_t perf_round_start = perf_now_us();
        if (ready < 0) {
            printf("[NET] select() returned error, breaking\n");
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
        game_world_tick(g_world, now);
        for (int i = 0; i < MAX_GAME_SESSIONS; ++i) {
            game_session_tick(&g_sessions[i], now);
        }
        game_world_flush(g_world);
        perf_add(PERF_LOOP, perf_now_us() - perf_round_start);
        http_server_tick(&g_http_server, now);

        int serial_cmd = g_pending_serial_cmd;
        if (serial_cmd != 0) {
            g_pending_serial_cmd = 0;
            if (serial_cmd == 1) {
                print_esp32_status();
            } else if (serial_cmd == 3) {
                char report[1400];
                perf_report(report, (int)sizeof(report));
                Serial.print(report);
            } else if (serial_cmd == 4) {
                perf_reset();
                Serial.println("[PERF] counters reset");
            } else if (serial_cmd == 5) {
                start_load_test(g_load_bots, g_load_seconds);
            } else if (serial_cmd == 2) {
                run_esp32_benchmark();
            }
        }

        /* Yield briefly to ensure FreeRTOS idle task and Wi-Fi stack stay fed */
        vTaskDelay(pdMS_TO_TICKS(1));
    }

    for (int i = 0; i < MAX_GAME_SESSIONS; ++i) {
        game_session_close(&g_sessions[i]);
    }
    for (int i = 0; i < MAX_PENDING_LOGINS; ++i) {
        pending_login_close(&g_pending_logins[i]);
    }
    net_close(login_listener);
    net_close(game_listener);
    http_server_shutdown(&g_http_server);
    net_shutdown();
    vTaskDelete(NULL);
}

/* ---- on-chip load test -----------------------------------------------------
 *
 * "load N S" logs N bot players in over lwIP loopback for S seconds. The bots
 * run in their own task on core 0 (the server owns core 1), speak the real
 * 7.70 protocol (RSA login block, XTEA frames), walk around Rookgaard, talk
 * and keep a few monsters spawned, so "perf" shows the server under a
 * realistic load without any Wi-Fi client. */

#include <lwip/sockets.h>

#define LOAD_MAX_BOTS 8

struct LoadBot {
    int sock;
    uint32_t key[4];
    uint32_t account;
    char name[24];
    uint32_t next_step_ms;
    uint32_t next_talk_ms;
    uint32_t next_spawn_ms;
    uint32_t received;
};

static const char* const k_bot_names[LOAD_MAX_BOTS] = {
    "Bot Alpha", "Bot Bravo", "Bot Charlie", "Bot Delta",
    "Bot Echo", "Bot Foxtrot", "Bot Golf", "Bot Hotel"
};

static int bot_send(LoadBot* bot, const uint8_t* payload, int len)
{
    uint8_t frame[256];
    if (len > (int)sizeof(frame) - FRAME_HEADER_BYTES - FRAME_PADDING_BYTES) {
        return 0;
    }
    memcpy(frame + FRAME_HEADER_BYTES, payload, (size_t)len);
    int n = frame_seal(frame, len, bot->key);
    return lwip_send(bot->sock, frame, n, 0) == n;
}

static int bot_say(LoadBot* bot, const char* text)
{
    uint8_t p[128];
    size_t len = strlen(text);
    if (len > 100) len = 100;
    p[0] = 0x96;
    p[1] = 0x01;
    p[2] = (uint8_t)len;
    p[3] = (uint8_t)(len >> 8);
    memcpy(p + 4, text, len);
    return bot_send(bot, p, (int)len + 4);
}

static int bot_connect(LoadBot* bot)
{
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(GAME_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bot->sock = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (bot->sock < 0 ||
        lwip_connect(bot->sock, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
        return 0;
    }
    /* 7.72 game login: 0x0A, u16 OS, u16 version, RSA block */
    uint8_t block[RSA_BLOCK_SIZE];
    for (int i = 0; i < RSA_BLOCK_SIZE; ++i) block[i] = (uint8_t)esp_random();
    int pos = 0;
    block[pos++] = 0;
    for (int i = 0; i < 4; ++i) {
        bot->key[i] = esp_random();
        memcpy(block + pos, &bot->key[i], 4);
        pos += 4;
    }
    block[pos++] = 0;                                   /* gamemaster flag */
    memcpy(block + pos, &bot->account, 4);
    pos += 4;
    const char* strings[2] = { bot->name, "botpass1" };
    for (int s = 0; s < 2; ++s) {
        uint16_t len = (uint16_t)strlen(strings[s]);
        block[pos++] = (uint8_t)len;
        block[pos++] = (uint8_t)(len >> 8);
        memcpy(block + pos, strings[s], len);
        pos += len;
    }
    if (!rsa_public_encrypt(block)) {
        return 0;
    }
    uint8_t packet[2 + 5 + RSA_BLOCK_SIZE];
    uint16_t body = 5 + RSA_BLOCK_SIZE;
    packet[0] = (uint8_t)body;
    packet[1] = (uint8_t)(body >> 8);
    packet[2] = 0x0A;
    packet[3] = 2; packet[4] = 0;                       /* OS */
    packet[5] = (uint8_t)(772 & 0xFF); packet[6] = (uint8_t)(772 >> 8);
    memcpy(packet + 7, block, RSA_BLOCK_SIZE);
    if (lwip_send(bot->sock, packet, sizeof(packet), 0) != (int)sizeof(packet)) {
        return 0;
    }
    int nonblocking = 1;
    lwip_ioctl(bot->sock, FIONBIO, &nonblocking);
    return 1;
}

struct LoadPlan {
    int bots;
    int seconds;
};

static void load_bot_task(void* param)
{
    LoadPlan plan = *(LoadPlan*)param;
    free(param);
    static LoadBot bots[LOAD_MAX_BOTS];
    memset(bots, 0, sizeof(bots));
    int connected = 0;
    for (int i = 0; i < plan.bots; ++i) {
        bots[i].account = 900001u + (uint32_t)i;
        snprintf(bots[i].name, sizeof(bots[i].name), "%s", k_bot_names[i]);
        if (bot_connect(&bots[i])) {
            ++connected;
        } else {
            printf("[LOAD] bot %s could not connect\n", bots[i].name);
            if (bots[i].sock >= 0) lwip_close(bots[i].sock);
            bots[i].sock = -1;
        }
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    printf("[LOAD] %d/%d bots connected, running %d s\n", connected, plan.bots, plan.seconds);
    uint32_t start = millis();
    uint32_t end = start + (uint32_t)plan.seconds * 1000u;
    static const uint8_t walk_ops[4] = { 0x65, 0x66, 0x67, 0x68 };
    uint8_t buf[2048];
    while ((int32_t)(millis() - end) < 0) {
        uint32_t now = millis();
        for (int i = 0; i < plan.bots; ++i) {
            LoadBot* bot = &bots[i];
            if (bot->sock < 0) continue;
            for (;;) {
                int n = lwip_recv(bot->sock, buf, sizeof(buf), 0);
                if (n > 0) { bot->received += (uint32_t)n; continue; }
                if (n == 0) { lwip_close(bot->sock); bot->sock = -1; }
                break;
            }
            if (bot->sock < 0 || now - start < 1500) continue;
            if ((int32_t)(now - bot->next_step_ms) >= 0) {
                uint8_t op = walk_ops[esp_random() & 3];
                bot_send(bot, &op, 1);
                bot->next_step_ms = now + 350 + (esp_random() % 300);
            }
            if ((int32_t)(now - bot->next_talk_ms) >= 0) {
                bot_say(bot, (esp_random() & 1) ? "hello, anyone selling a sword?" : "exura");
                bot->next_talk_ms = now + 2500 + (esp_random() % 2500);
            }
            if (i < 2 && (int32_t)(now - bot->next_spawn_ms) >= 0) {
                bot_say(bot, (i == 0) ? "/spawn rat 3" : "/spawn snake 2");
                bot->next_spawn_ms = now + 8000;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    uint32_t total = 0;
    for (int i = 0; i < plan.bots; ++i) {
        if (bots[i].sock >= 0) {
            uint8_t logout = 0x14;
            bot_send(&bots[i], &logout, 1);
            vTaskDelay(pdMS_TO_TICKS(50));
            lwip_close(bots[i].sock);
        }
        total += bots[i].received;
    }
    printf("[LOAD] finished: bots received %u KB in %d s; send \"perf\" for the profile\n",
           (unsigned)(total / 1024), plan.seconds);
    vTaskDelete(NULL);
}

/* Runs inside the server task: creates the bot accounts (the account table
 * belongs to that task), resets the profiler and starts the bot task. */
static void start_load_test(int bots, int seconds)
{
    if (bots < 1) bots = 1;
    if (bots > LOAD_MAX_BOTS) bots = LOAD_MAX_BOTS;
    if (seconds < 5) seconds = 5;
    for (int i = 0; i < bots; ++i) {
        char err[128];
        if (!account_create(900001u + (uint32_t)i, "botpass1", k_bot_names[i],
                            err, (int)sizeof(err))) {
            printf("[LOAD] account for %s: %s\n", k_bot_names[i], err);
        }
    }
    perf_reset();
    LoadPlan* plan = (LoadPlan*)malloc(sizeof(LoadPlan));
    plan->bots = bots;
    plan->seconds = seconds;
    xTaskCreatePinnedToCore(load_bot_task, "load_bots", 12288, plan, 4, NULL, 0);
}

void setup()
{
    Serial.begin(115200);
    delay(200);

    Serial.println("\n\n==============================================");
    Serial.println("  TibiaESP 7.7 ESP32-S3 Server Starting Up   ");
    Serial.println("==============================================");

    Serial.printf("[PSRAM] Free PSRAM: %u bytes\n", (unsigned)ESP.getFreePsram());
    Serial.printf("[HEAP]  Free Heap:  %u bytes\n", (unsigned)ESP.getFreeHeap());

    /* Mount LittleFS from the 12.8MB spiffs partition */
    if (!LittleFS.begin(false, "/littlefs", 32, "spiffs")) {
        Serial.println("[FS] ERROR: LittleFS mount failed! Please upload filesystem image (uploadfs).");
    } else {
        Serial.printf("[FS] LittleFS mounted successfully. Total: %u KB, Used: %u KB\n",
                      (unsigned)(LittleFS.totalBytes() / 1024),
                      (unsigned)(LittleFS.usedBytes() / 1024));
    }

    /* Start server task on Core 1 with 32KB stack. The stack comes from
     * internal RAM, so it is created before Wi-Fi fragments that heap; the
     * task loads the world and waits for g_wifi_ready before listening. */
    Serial.printf("[HEAP]  Before server task: free %u, largest block %u bytes\n",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (xTaskCreatePinnedToCore(server_task, "tibia_srv", 32768, NULL, 5, NULL, 1) != pdPASS) {
        Serial.println("[ERROR] Could not start the server task: not enough internal RAM for its stack.");
    }

    /* Start Wi-Fi in AP + STA mode */
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP("TibiaESP", "tibia1234");
    IPAddress apIP = WiFi.softAPIP();
    Serial.printf("[WIFI] Access Point started: SSID='TibiaESP', Password='tibia1234'\n");
    Serial.printf("[WIFI] SoftAP IP: %s\n", apIP.toString().c_str());

    login_set_game_ip(apIP.toString().c_str());
    g_wifi_ready = 1;
    Serial.printf("[HEAP]  After Wi-Fi: free %u, largest block %u bytes\n",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

static void print_esp32_status()
{
    Serial.println("\n=== TIBIAESP ESP32-S3 LIVE HARDWARE STATUS ===");
    Serial.printf("CPU Freq      : %u MHz (Xtensa LX7 Dual-Core)\n", (unsigned)ESP.getCpuFreqMHz());
    Serial.printf("Free Heap     : %u / %u bytes\n", (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getHeapSize());
    Serial.printf("Free PSRAM    : %u / %u bytes\n", (unsigned)ESP.getFreePsram(), (unsigned)ESP.getPsramSize());
    Serial.printf("LittleFS      : %u / %u KB used\n",
                  (unsigned)(LittleFS.usedBytes() / 1024),
                  (unsigned)(LittleFS.totalBytes() / 1024));
    Serial.printf("SoftAP IP     : %s (Login=%d, Game=%d, HTTP=%d)\n",
                  WiFi.softAPIP().toString().c_str(), LOGIN_PORT, GAME_PORT, HTTP_PORT);
    Serial.printf("Catalogs      : Monsters=%u, Homes=%u, NPCs=%u, Houses=%d%s\n",
                  monster_catalog_count(), monster_home_catalog_count(),
                  npc_catalog_count(), houses_count(),
                  houses_loaded_from_cache() ? " (cached)" : "");
    Serial.printf("MoveUse Rules : Portals=%d, CoordRules=%d, PAK=%d\n",
                  world_map_portal_count(), world_map_coord_rule_count(),
                  world_map_pak_enabled());
    Serial.printf("Boot Timings  : Total=%u ms (Map=%u, Mon=%u, Homes=%u, NPC=%u, Houses=%u, World=%u)\n",
                  (unsigned)g_boot_total_ms, (unsigned)g_boot_map_ms, (unsigned)g_boot_mon_ms,
                  (unsigned)g_boot_homes_ms, (unsigned)g_boot_npc_ms, (unsigned)g_boot_houses_ms,
                  (unsigned)g_boot_world_ms);
    if (g_world) {
        int active_players = 0;
        int active_mons = 0;
        for (int i = 0; i < g_world->session_count; ++i) {
            if (g_world->sessions[i].active) ++active_players;
        }
        for (int i = 0; i < MAX_MONSTERS; ++i) {
            if (g_world->monsters[i].active && g_world->monsters[i].health > 0) ++active_mons;
        }
        Serial.printf("World State   : ActivePlayers=%d/%d, AliveMonsters=%d/%d, ActiveHomes=%u, NPCs=%u\n",
                      active_players, g_world->session_count,
                      active_mons, MAX_MONSTERS,
                      g_world->monster_home_count, g_world->npc_count);
    }
    Serial.println("==============================================");
}

static void run_esp32_benchmark()
{
    Serial.println("\n=== TIBIAESP ESP32-S3 ON-CHIP HARDWARE BENCHMARK ===");
    const int N = 10000;

    /* 1. O(log N) Portal Lookup Benchmark */
    uint32_t t0 = micros();
    int portal_hits = 0;
    for (int i = 0; i < N; ++i) {
        uint16_t dx, dy; uint8_t dz, ss;
        portal_hits += world_map_find_portal(32097 + (i & 7), 32219, 7, &dx, &dy, &dz, &ss);
    }
    uint32_t dt_portal = micros() - t0;

    /* 2. O(log N) Coordinate Action Rule Lookup Benchmark */
    static char rule_buf[2][512];
    t0 = micros();
    int coord_hits = 0;
    for (int i = 0; i < N; ++i) {
        coord_hits += world_map_get_coord_rules(MOVEUSE_TRIGGER_COLLISION, 32091 + (i & 7), 32205, 8, 431, rule_buf, 2);
    }
    uint32_t dt_coord = micros() - t0;

    /* 3. O(log N) House Door Spatial Index Benchmark */
    t0 = micros();
    int house_hits = 0;
    for (int i = 0; i < N; ++i) {
        if (house_find_by_door(32090 + (i & 31), 32200, 7, NULL) != 0) ++house_hits;
    }
    uint32_t dt_house = micros() - t0;

    /* 4. Cached Map Tile Read Benchmark */
    static WorldMapTile tile;
    t0 = micros();
    int tile_hits = 0;
    for (int i = 0; i < N; ++i) {
        tile_hits += world_map_get_tile(32097 + (i & 15), 32219 + ((i >> 4) & 15), 7, &tile);
    }
    uint32_t dt_tile = micros() - t0;

    /* RSA-1024 login block decryption (runs once per login, blocking) */
    static uint8_t rsa_block[RSA_BLOCK_SIZE];
    for (int i = 0; i < RSA_BLOCK_SIZE; ++i) rsa_block[i] = (uint8_t)(i * 7 + 3);
    rsa_block[0] = 0;
    rsa_public_encrypt(rsa_block);
    static uint8_t rsa_work[RSA_BLOCK_SIZE];
    t0 = micros();
    int rsa_ok = 0;
    for (int i = 0; i < 5; ++i) {
        memcpy(rsa_work, rsa_block, RSA_BLOCK_SIZE);
        rsa_ok += rsa_decrypt(rsa_work);
    }
    uint32_t dt_rsa = micros() - t0;
    Serial.printf("[BENCH] RSA-1024 decrypt   : %u us / 5 ops (%.1f ms/op, ok=%d)\n",
                  (unsigned)dt_rsa, (double)dt_rsa / 5000.0, rsa_ok);

    /* 5. Game World Tick Benchmark (1000 ticks) */
    uint32_t dt_tick = 0;
    if (g_world) {
        uint32_t base_ms = net_now_ms();
        t0 = micros();
        for (int i = 0; i < 1000; ++i) {
            game_world_tick(g_world, base_ms);
        }
        dt_tick = micros() - t0;
    }

    Serial.printf("[BENCH] Portal O(log N)     : %u us / %d ops (%.2f us/op, hits=%d)\n",
                  (unsigned)dt_portal, N, (double)dt_portal / N, portal_hits);
    Serial.printf("[BENCH] CoordRule O(log N)  : %u us / %d ops (%.2f us/op, hits=%d)\n",
                  (unsigned)dt_coord, N, (double)dt_coord / N, coord_hits);
    Serial.printf("[BENCH] HouseDoor O(log N)  : %u us / %d ops (%.2f us/op, hits=%d)\n",
                  (unsigned)dt_house, N, (double)dt_house / N, house_hits);
    Serial.printf("[BENCH] MapTile Cache Read  : %u us / %d ops (%.2f us/op, hits=%d)\n",
                  (unsigned)dt_tile, N, (double)dt_tile / N, tile_hits);
    Serial.printf("[BENCH] game_world_tick()   : %u us / 1000 ticks (%.2f us/tick)\n",
                  (unsigned)dt_tick, (double)dt_tick / 1000.0);
    Serial.println("=== BENCHMARK COMPLETE ===");
}

void loop()
{
    if (Serial.available()) {
        String cmd = Serial.readStringUntil('\n');
        cmd.trim();
        if (cmd.equalsIgnoreCase("status")) {
            g_pending_serial_cmd = 1;
        } else if (cmd.equalsIgnoreCase("bench")) {
            g_pending_serial_cmd = 2;
        } else if (cmd.equalsIgnoreCase("verbose")) {
            game_set_trace_logging(!game_trace_logging());
            Serial.printf("[LOG] per-action trace %s\n", game_trace_logging() ? "on" : "off");
        } else if (cmd.equalsIgnoreCase("perf")) {
            g_pending_serial_cmd = 3;
        } else if (cmd.equalsIgnoreCase("perfreset")) {
            g_pending_serial_cmd = 4;
        } else if (cmd.startsWith("load")) {
            /* load <bots> <seconds>: loopback bot players on core 0 */
            int bots = 4, seconds = 30;
            sscanf(cmd.c_str() + 4, "%d %d", &bots, &seconds);
            g_load_bots = bots;
            g_load_seconds = seconds;
            g_pending_serial_cmd = 5;
        }
    }
    vTaskDelay(pdMS_TO_TICKS(50));
}
