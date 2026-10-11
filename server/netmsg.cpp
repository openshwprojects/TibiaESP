/*
 * netmsg.cpp - see netmsg.h
 */
#include "netmsg.h"

#include <string.h>

/* ---- reader ---------------------------------------------------------- */

void nmr_init(NetMsgReader* r, const uint8_t* buf, int len)
{
    r->buf = buf;
    r->len = len;
    r->pos = 0;
    r->error = 0;
}

int nmr_remaining(const NetMsgReader* r)
{
    return r->len - r->pos;
}

static int nmr_need(NetMsgReader* r, int n)
{
    if (r->error || n < 0 || nmr_remaining(r) < n) {
        r->error = 1;
        return 0;
    }
    return 1;
}

uint8_t nmr_u8(NetMsgReader* r)
{
    if (!nmr_need(r, 1)) {
        return 0;
    }
    return r->buf[r->pos++];
}

uint16_t nmr_u16(NetMsgReader* r)
{
    if (!nmr_need(r, 2)) {
        return 0;
    }
    const uint8_t* p = r->buf + r->pos;
    r->pos += 2;
    return (uint16_t)(p[0] | (p[1] << 8));
}

uint32_t nmr_u32(NetMsgReader* r)
{
    if (!nmr_need(r, 4)) {
        return 0;
    }
    const uint8_t* p = r->buf + r->pos;
    r->pos += 4;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void nmr_skip(NetMsgReader* r, int n)
{
    if (nmr_need(r, n)) {
        r->pos += n;
    }
}

const uint8_t* nmr_bytes(NetMsgReader* r, int n)
{
    if (!nmr_need(r, n)) {
        return 0;
    }
    const uint8_t* p = r->buf + r->pos;
    r->pos += n;
    return p;
}

int nmr_string(NetMsgReader* r, char* out, int outcap)
{
    if (outcap > 0) {
        out[0] = 0;
    }
    int n = nmr_u16(r);
    const uint8_t* p = nmr_bytes(r, n);
    if (p == 0) {
        return -1;
    }
    int copy = n;
    if (copy > outcap - 1) {
        copy = outcap - 1;
    }
    if (copy > 0) {
        memcpy(out, p, (size_t)copy);
        out[copy] = 0;
    }
    return n;
}

/* ---- writer ---------------------------------------------------------- */

void nmw_init(NetMsgWriter* w, uint8_t* buf, int cap)
{
    w->buf = buf;
    w->cap = cap;
    w->len = 0;
    w->error = 0;
}

static int nmw_room(NetMsgWriter* w, int n)
{
    if (w->error || n < 0 || w->cap - w->len < n) {
        w->error = 1;
        return 0;
    }
    return 1;
}

void nmw_u8(NetMsgWriter* w, uint8_t v)
{
    if (nmw_room(w, 1)) {
        w->buf[w->len++] = v;
    }
}

void nmw_u16(NetMsgWriter* w, uint16_t v)
{
    if (nmw_room(w, 2)) {
        w->buf[w->len++] = (uint8_t)v;
        w->buf[w->len++] = (uint8_t)(v >> 8);
    }
}

void nmw_u32(NetMsgWriter* w, uint32_t v)
{
    if (nmw_room(w, 4)) {
        w->buf[w->len++] = (uint8_t)v;
        w->buf[w->len++] = (uint8_t)(v >> 8);
        w->buf[w->len++] = (uint8_t)(v >> 16);
        w->buf[w->len++] = (uint8_t)(v >> 24);
    }
}

void nmw_bytes(NetMsgWriter* w, const uint8_t* p, int n)
{
    if (nmw_room(w, n)) {
        memcpy(w->buf + w->len, p, (size_t)n);
        w->len += n;
    }
}

void nmw_string(NetMsgWriter* w, const char* s)
{
    size_t n = strlen(s);
    if (n > 0xFFFF) {
        w->error = 1;
        return;
    }
    nmw_u16(w, (uint16_t)n);
    nmw_bytes(w, (const uint8_t*)s, (int)n);
}
