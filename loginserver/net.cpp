/*
 * net.cpp - see net.h
 */
#include "net.h"

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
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
#  include <errno.h>
#  define NET_FD(s)      ((int)(s))
#  define NET_CLOSE(s)   close(NET_FD(s))
#  define NET_LAST_ERROR() errno
#else
#  include <sys/types.h>
#  include <sys/socket.h>
#  include <sys/time.h>
#  include <netinet/in.h>
#  include <arpa/inet.h>
#  include <unistd.h>
#  include <errno.h>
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
    if (listen(NET_FD(s), 4) != 0) {
        fprintf(stderr, "listen() failed, error %d\n", NET_LAST_ERROR());
        NET_CLOSE(s);
        return NET_INVALID_SOCK;
    }
    return s;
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

int net_recv_exact(net_sock s, uint8_t* buf, int len)
{
    int got = 0;
    while (got < len) {
        int n = (int)recv(NET_FD(s), (char*)buf + got, (size_t)(len - got), 0);
        if (n <= 0) {
            return 0;               /* closed, timed out or failed */
        }
        got += n;
    }
    return 1;
}

int net_send_all(net_sock s, const uint8_t* buf, int len)
{
    int sent = 0;
    while (sent < len) {
        int n = (int)send(NET_FD(s), (const char*)buf + sent, (size_t)(len - sent), 0);
        if (n <= 0) {
            return 0;
        }
        sent += n;
    }
    return 1;
}

void net_close(net_sock s)
{
    if (s != NET_INVALID_SOCK) {
        NET_CLOSE(s);
    }
}
