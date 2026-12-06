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

/* Read whatever is currently available. Call only after net_select() says
 * the socket is readable; this never waits for the rest of an application
 * packet. Returns bytes read, 0 on close, -1 on error. */
int      net_recv_some(net_sock s, uint8_t* buf, int capacity);

/* Write all len bytes within one total deadline. Returns 1 on success. */
int      net_send_all(net_sock s, const uint8_t* buf, int len,
                      int timeout_ms);

void     net_close(net_sock s);

/* Wait until one of the sockets is readable (a listener becomes readable
 * when a client connects) or timeout_ms elapses. Returns a bit mask with
 * bit i set when socks[i] is readable (for i < 31), 0 on timeout, -1 on error. */
int      net_select(const net_sock* socks, int count, int timeout_ms);

/* Extended select supporting >31 sockets. Sets ready_out[i] = 1 when socks[i]
 * is readable. Returns number of ready sockets, 0 on timeout, -1 on error. */
int      net_select_ex(const net_sock* socks, int count, int timeout_ms,
                       uint8_t* ready_out);

/* Monotonic millisecond clock. Wraps after ~49 days: only use differences.
 * Scales smoothly with net_set_time_scale() for accelerated world simulation. */
uint32_t net_now_ms(void);

/* Unscaled wall-clock millisecond clock for socket I/O deadlines. */
uint32_t net_real_now_ms(void);

/* Simulation clock multiplier (1 = real-time default, 2..100 = accelerated). */
void     net_set_time_scale(uint32_t scale);
uint32_t net_get_time_scale(void);

#endif /* TIBIAESP_NET_H */
