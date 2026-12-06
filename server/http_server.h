/*
 * http_server.h - Embedded HTTP web dashboard and monitoring server.
 *
 * Lightweight, non-blocking, zero-allocation HTTP server for ESP32 and PC.
 * Serves an interactive HTML/CSS dashboard on port 80, real-time JSON metrics,
 * and admin controls (server-wide broadcast and character save).
 */
#ifndef TIBIAESP_HTTP_SERVER_H
#define TIBIAESP_HTTP_SERVER_H

#include "net.h"
#include "world_map.h"
#include "game_session.h"
#include <stdint.h>
#include <stddef.h>

#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
#define HTTP_SERVER_MAX_CLIENTS   2
#define HTTP_SERVER_REQ_BUF_SIZE  1024
#else
#define HTTP_SERVER_MAX_CLIENTS   8
#define HTTP_SERVER_REQ_BUF_SIZE  4096
#endif

struct HttpClient {
    net_sock sock;
    int active;
    uint32_t deadline_ms;
    int used;
    char peer_ip[32];
    char buffer[HTTP_SERVER_REQ_BUF_SIZE];
};

struct HttpServer {
    net_sock listener;
    uint16_t port;
    GameWorld* world;
    GameSession* sessions;
    int max_sessions;
    uint32_t start_time_ms;
    HttpClient clients[HTTP_SERVER_MAX_CLIENTS];
};

int      http_server_init(HttpServer* srv, GameWorld* world, GameSession* sessions, int max_sessions, uint16_t port);
void     http_server_shutdown(HttpServer* srv);
net_sock http_server_listener(const HttpServer* srv);
void     http_server_accept(HttpServer* srv);
void     http_server_client_readable(HttpServer* srv, int client_idx);
void     http_server_tick(HttpServer* srv, uint32_t now_ms);
int      http_server_get_socks(const HttpServer* srv, net_sock* out_socks, int* out_client_indices, int max_socks);

#endif /* TIBIAESP_HTTP_SERVER_H */
