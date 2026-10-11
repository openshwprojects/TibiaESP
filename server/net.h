/*
 * net.h - the thin slice of BSD sockets the server needs.
 *
 * Implemented for Winsock (Windows), POSIX sockets (Linux/macOS) and lwIP
 * (ESP-IDF) in net.cpp; the rest of the server never touches a socket
 * header directly.
 */
#ifndef TIBIAESP_NET_H
#define TIBIAESP_NET_H

#include <stdint.h>
#include <stddef.h>

/* Wide enough for an int fd and for a Windows SOCKET handle. */
typedef intptr_t net_sock;
#define NET_INVALID_SOCK ((net_sock)-1)

int      net_init(void);                 /* once at start-up, 1 on success */
void     net_shutdown(void);

/* Listening TCP socket bound to every interface on the given port. */
net_sock net_listen(uint16_t port);

/* Blocks until a client connects. peer_ip receives the dotted address. */
net_sock net_accept(net_sock listener, char* peer_ip, int peer_ip_cap);

void     net_set_recv_timeout(net_sock s, int milliseconds);

/* Read exactly len bytes. Returns 1 on success, 0 on timeout/close/error. */
int      net_recv_exact(net_sock s, uint8_t* buf, int len);

/* Write all len bytes. Returns 1 on success. */
int      net_send_all(net_sock s, const uint8_t* buf, int len);

void     net_close(net_sock s);

/* Wait until one of the sockets is readable (a listener becomes readable
 * when a client connects) or timeout_ms elapses. Returns a bit mask with
 * bit i set when socks[i] is readable, 0 on timeout, -1 on error. */
int      net_select(const net_sock* socks, int count, int timeout_ms);

/* Monotonic millisecond clock. Wraps after ~49 days: only use differences. */
uint32_t net_now_ms(void);

#endif /* TIBIAESP_NET_H */
