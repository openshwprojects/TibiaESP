/*
 * net.cpp - see net.h
 */
#include "net.h"

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#  ifndef FD_SETSIZE
#    define FD_SETSIZE 2048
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
    if (listen(NET_FD(s), SOMAXCONN) != 0) {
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
    uint32_t started_ms = net_real_now_ms();
    while (sent < len) {
        uint32_t elapsed_ms = net_real_now_ms() - started_ms;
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

static uint64_t net_real_now_us(void);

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

    uint32_t scale = net_get_time_scale();
    uint64_t wait_us = 0u;
    if (timeout_ms > 0) {
        wait_us = ((uint64_t)(uint32_t)timeout_ms * (uint64_t)1000u) /
                  (uint64_t)(scale > 0u ? scale : 1u);
        if (wait_us == 0u) {
            wait_us = 250u;
        }
    }

#if defined(_WIN32)
    /* On Windows, Winsock select() rounds sub-quantum sleeps up to ~15.6ms,
     * which equals >1.1s of virtual game time at 75x --sim-speed. When clock
     * acceleration is active (scale > 1) and wait_us < 15000, use a Win10+
     * CREATE_WAITABLE_TIMER_HIGH_RESOLUTION timer for zero-CPU sub-ms sleeps
     * (polling sockets once on entry and every <= 2ms), eliminating busy-spin
     * kernel CPU burn! */
    if (scale > 1u && wait_us > 0u && wait_us < (uint64_t)15000u) {
        typedef HANDLE (WINAPI *CreateWaitableTimerExWFn)(
            LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, DWORD);
        static HANDLE s_hires_timer = NULL;
        static int s_hires_inited = 0;
        if (!s_hires_inited) {
            s_hires_inited = 1;
            HMODULE k32 = GetModuleHandleA("kernel32.dll");
            if (k32) {
                CreateWaitableTimerExWFn fn =
                    (CreateWaitableTimerExWFn)(void*)GetProcAddress(k32, "CreateWaitableTimerExW");
                if (fn) {
                    /* CREATE_WAITABLE_TIMER_MANUAL_RESET (0x1) | CREATE_WAITABLE_TIMER_HIGH_RESOLUTION (0x2) */
                    s_hires_timer = fn(NULL, NULL, 0x00000003u, TIMER_ALL_ACCESS);
                }
            }
        }
        uint64_t start_us = net_real_now_us();
        for (;;) {
            fd_set pollfds;
            pollfds.fd_count = readfds.fd_count;
            for (u_int j = 0; j < readfds.fd_count; ++j) {
                pollfds.fd_array[j] = readfds.fd_array[j];
            }
            struct timeval ztv;
            ztv.tv_sec = 0;
            ztv.tv_usec = 0;
            int pr = select(maxfd + 1, &pollfds, 0, 0, &ztv);
            if (pr < 0) {
                fprintf(stderr, "select() failed, error %d\n", NET_LAST_ERROR());
                return -1;
            }
            if (pr > 0) {
                for (int i = 0; i < count; ++i) {
                    if (FD_ISSET(NET_FD(socks[i]), &pollfds) && ready_out) {
                        ready_out[i] = 1;
                    }
                }
                return pr;
            }
            uint64_t elapsed_us = net_real_now_us() - start_us;
            if (elapsed_us >= wait_us) {
                return 0;
            }
            uint64_t rem_us = wait_us - elapsed_us;
            if (s_hires_timer) {
                uint64_t chunk_us = rem_us < (uint64_t)500u ? (uint64_t)500u
                                  : (rem_us > (uint64_t)2500u ? (uint64_t)2500u : rem_us);
                LARGE_INTEGER due;
                due.QuadPart = -(LONGLONG)(chunk_us * (uint64_t)10u);
                if (SetWaitableTimer(s_hires_timer, &due, 0, NULL, NULL, FALSE)) {
                    WaitForSingleObject(s_hires_timer, INFINITE);
                    continue;
                }
            }
            SwitchToThread();
        }
    }
#endif

    struct timeval tv;
    tv.tv_sec = (long)(wait_us / (uint64_t)1000000u);
    tv.tv_usec = (long)(wait_us % (uint64_t)1000000u);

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

static uint32_t g_time_scale     = 1u;
static uint8_t  g_clock_inited   = 0u;
static uint64_t g_real_anchor_us = 0u;
static uint32_t g_virt_anchor_ms = 1000u;

static uint64_t net_real_now_us(void)
{
#if defined(_WIN32)
    static uint64_t s_qpc_freq = 0u;
    static int s_qpc_is_10mhz = 0;
    LARGE_INTEGER counter;
    if (s_qpc_freq == 0u) {
        LARGE_INTEGER frequency;
        if (QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0) {
            s_qpc_freq = (uint64_t)frequency.QuadPart;
            s_qpc_is_10mhz = (s_qpc_freq == (uint64_t)10000000u) ? 1 : 0;
        }
    }
    if (s_qpc_freq != 0u && QueryPerformanceCounter(&counter)) {
        uint64_t ticks = (uint64_t)counter.QuadPart;
        if (s_qpc_is_10mhz) {
            return ticks / (uint64_t)10u;
        }
        return (ticks / s_qpc_freq) * (uint64_t)1000000u +
               ((ticks % s_qpc_freq) * (uint64_t)1000000u) / s_qpc_freq;
    }
    return (uint64_t)GetTickCount() * (uint64_t)1000u;
#elif defined(ESP_PLATFORM)
    return (uint64_t)esp_timer_get_time();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * (uint64_t)1000000u +
           (uint64_t)ts.tv_nsec / (uint64_t)1000u;
#endif
}

uint32_t net_real_now_ms(void)
{
    return (uint32_t)(net_real_now_us() / (uint64_t)1000u);
}

static void net_ensure_clock(uint64_t now_us)
{
    if (!g_clock_inited) {
        g_real_anchor_us = now_us;
        g_virt_anchor_ms = 1000u;
        g_clock_inited = 1u;
    }
}

void net_set_time_scale(uint32_t scale)
{
    if (scale < 1u) scale = 1u;
    if (scale > 100u) scale = 100u;
    uint64_t now_us = net_real_now_us();
    net_ensure_clock(now_us);
    g_virt_anchor_ms += (uint32_t)(((now_us - g_real_anchor_us) *
                                    (uint64_t)g_time_scale) /
                                   (uint64_t)1000u);
    g_real_anchor_us = now_us;
    g_time_scale = scale;
}

uint32_t net_get_time_scale(void)
{
    return g_time_scale > 0u ? g_time_scale : 1u;
}

uint32_t net_now_ms(void)
{
    uint64_t now_us = net_real_now_us();
    net_ensure_clock(now_us);
    return g_virt_anchor_ms +
           (uint32_t)(((now_us - g_real_anchor_us) * (uint64_t)g_time_scale) /
                      (uint64_t)1000u);
}
