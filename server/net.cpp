/*
 * net.cpp - see net.h
 */
#include "net.h"

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#  ifndef FD_SETSIZE
#    define FD_SETSIZE 256
#  endif
#  ifndef _WIN32_WINNT
#    define _WIN32_WINNT 0x0501
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  define NET_FD(s)      ((SOCKET)(s))
#  define NET_CLOSE(s)   closesocket(NET_FD(s))
#  define NET_LAST_ERROR() ((int)WSAGetLastError())
#elif defined(ESP_PLATFORM)
#  include "lwip/sockets.h"
#  include "esp_timer.h"
#  include <sys/time.h>
#  include <errno.h>
#  define NET_FD(s)      ((int)(s))
#  define NET_CLOSE(s)   close(NET_FD(s))
#  define NET_LAST_ERROR() errno
#else
#  include <sys/types.h>
#  include <sys/socket.h>
#  include <sys/select.h>
#  include <sys/time.h>
#  include <netinet/in.h>
#  include <netinet/tcp.h>
#  include <arpa/inet.h>
#  include <unistd.h>
#  include <errno.h>
#  include <time.h>
#  include <signal.h>
#  define NET_FD(s)      ((int)(s))
#  define NET_CLOSE(s)   close(NET_FD(s))
#  define NET_LAST_ERROR() errno
#endif

int net_init(void)
{
#if defined(_WIN32)
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        fprintf(stderr, "WSAStartup failed\n");
        return 0;
    }
#elif !defined(ESP_PLATFORM)
    /* A peer can disappear between select() and a broadcast. Do not let a
     * POSIX SIGPIPE terminate the whole multiplayer process. */
    signal(SIGPIPE, SIG_IGN);
#endif
    return 1;
}

void net_shutdown(void)
{
#if defined(_WIN32)
    WSACleanup();
#endif
}

net_sock net_listen(uint16_t port)
{
    net_sock s = (net_sock)socket(AF_INET, SOCK_STREAM, 0);
    if (s == NET_INVALID_SOCK) {
        fprintf(stderr, "socket() failed, error %d\n", NET_LAST_ERROR());
        return NET_INVALID_SOCK;
    }

#if !defined(_WIN32)
    /* Lets us restart right away while the old socket is in TIME_WAIT.
     * (On Windows SO_REUSEADDR means something more dangerous, so skip.) */
    int yes = 1;
    setsockopt(NET_FD(s), SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
#endif

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(NET_FD(s), (struct sockaddr*)&addr, sizeof(addr)) != 0) {
        fprintf(stderr, "bind() to port %u failed, error %d (port in use?)\n", (unsigned)port, NET_LAST_ERROR());
        NET_CLOSE(s);
        return NET_INVALID_SOCK;
    }
#if defined(ESP_PLATFORM)
    if (listen(NET_FD(s), 8) != 0) {
#else
    if (listen(NET_FD(s), 128) != 0) {
#endif
        fprintf(stderr, "listen() failed, error %d\n", NET_LAST_ERROR());
        NET_CLOSE(s);
        return NET_INVALID_SOCK;
    }
    return s;
}

static void net_set_send_timeout(net_sock s, int milliseconds)
{
#if defined(_WIN32)
    DWORD tv = (DWORD)milliseconds;
#else
    struct timeval tv;
    tv.tv_sec = milliseconds / 1000;
    tv.tv_usec = (milliseconds % 1000) * 1000;
#endif
    setsockopt(NET_FD(s), SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));
}

net_sock net_accept(net_sock listener, char* peer_ip, int peer_ip_cap)
{
    struct sockaddr_in peer;
    socklen_t peer_len = sizeof(peer);
    memset(&peer, 0, sizeof(peer));

    net_sock s = (net_sock)accept(NET_FD(listener), (struct sockaddr*)&peer, &peer_len);
    if (s == NET_INVALID_SOCK) {
        fprintf(stderr, "accept() failed, error %d\n", NET_LAST_ERROR());
        return NET_INVALID_SOCK;
    }

    int nodelay = 1;
    setsockopt(NET_FD(s), IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));
    net_set_send_timeout(s, 2000);

    if (peer_ip != 0 && peer_ip_cap > 0) {
        uint32_t a = ntohl(peer.sin_addr.s_addr);
        snprintf(peer_ip, (size_t)peer_ip_cap, "%u.%u.%u.%u",
                 (unsigned)((a >> 24) & 255), (unsigned)((a >> 16) & 255),
                 (unsigned)((a >> 8) & 255), (unsigned)(a & 255));
    }
    return s;
}

void net_set_recv_timeout(net_sock s, int milliseconds)
{
#if defined(_WIN32)
    DWORD tv = (DWORD)milliseconds;
#else
    struct timeval tv;
    tv.tv_sec = milliseconds / 1000;
    tv.tv_usec = (milliseconds % 1000) * 1000;
#endif
    setsockopt(NET_FD(s), SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
}

int net_recv_some(net_sock s, uint8_t* buf, int capacity)
{
    if (capacity <= 0) {
        return -1;
    }
    return (int)recv(NET_FD(s), (char*)buf, (size_t)capacity, 0);
}

int net_send_all(net_sock s, const uint8_t* buf, int len, int timeout_ms)
{
    if (len <= 0) {
        return 1;
    }
    if (timeout_ms <= 0) {
        return 0;
    }
    /* Fast path: when the socket send buffer has space, send() accepts the
     * full payload in one syscall without GetTickCount() or setsockopt(). */
    int n = (int)send(NET_FD(s), (const char*)buf, (size_t)len, 0);
    if (n == len) {
        return 1;
    }
    if (n <= 0) {
        return 0;
    }
    int sent = n;
    uint32_t started_ms = net_now_ms();
    while (sent < len) {
        uint32_t elapsed_ms = net_now_ms() - started_ms;
        if (elapsed_ms >= (uint32_t)timeout_ms) {
            return 0;
        }
        net_set_send_timeout(s, timeout_ms - (int)elapsed_ms);
        n = (int)send(NET_FD(s), (const char*)buf + sent, (size_t)(len - sent), 0);
        if (n <= 0) {
            return 0;
        }
        sent += n;
    }
    net_set_send_timeout(s, 2000);
    return 1;
}

void net_close(net_sock s)
{
    if (s != NET_INVALID_SOCK) {
#if defined(_WIN32)
        shutdown(NET_FD(s), SD_SEND);
#elif defined(ESP_PLATFORM) || defined(__unix__) || defined(__APPLE__)
        shutdown(NET_FD(s), SHUT_WR);
#endif
        NET_CLOSE(s);
    }
}

int net_select_ex(const net_sock* socks, int count, int timeout_ms,
                  uint8_t* ready_out)
{
    if (ready_out && count > 0) {
        memset(ready_out, 0, (size_t)count);
    }
    fd_set readfds;
    FD_ZERO(&readfds);

    int maxfd = -1;                 /* POSIX wants the highest fd + 1 */
    for (int i = 0; i < count; ++i) {
        FD_SET(NET_FD(socks[i]), &readfds);
        if ((int)socks[i] > maxfd) {
            maxfd = (int)socks[i];
        }
    }

    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    int r = select(maxfd + 1, &readfds, 0, 0, &tv);
    if (r < 0) {
        fprintf(stderr, "select() failed, error %d\n", NET_LAST_ERROR());
        return -1;
    }
    if (r == 0) {
        return 0;
    }

    for (int i = 0; i < count; ++i) {
        if (FD_ISSET(NET_FD(socks[i]), &readfds)) {
            if (ready_out) {
                ready_out[i] = 1;
            }
        }
    }
    return r;
}

int net_select(const net_sock* socks, int count, int timeout_ms)
{
    uint8_t ready_flags[256];
    int cap = count < 256 ? count : 256;
    int r = net_select_ex(socks, cap, timeout_ms, ready_flags);
    if (r <= 0) {
        return r;
    }
    int mask = 0;
    for (int i = 0; i < cap && i < 31; ++i) {
        if (ready_flags[i]) {
            mask |= (1 << i);
        }
    }
    return mask ? mask : 1;
}

uint32_t net_now_ms(void)
{
#if defined(_WIN32)
    return (uint32_t)GetTickCount();
#elif defined(ESP_PLATFORM)
    return (uint32_t)(esp_timer_get_time() / 1000);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
#endif
}
