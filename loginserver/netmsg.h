/*
 * netmsg.h - bounds-checked reader/writer for Tibia network messages.
 *
 * All integers are little-endian, strings are a u16 length followed by the
 * raw characters (no terminator). Every operation is bounds checked; once
 * something does not fit the "error" flag is set and stays set.
 */
#ifndef TIBIAESP_NETMSG_H
#define TIBIAESP_NETMSG_H

#include <stdint.h>

struct NetMsgReader {
    const uint8_t* buf;
    int            len;
    int            pos;
    int            error;
};

void           nmr_init(NetMsgReader* r, const uint8_t* buf, int len);
int            nmr_remaining(const NetMsgReader* r);
uint8_t        nmr_u8(NetMsgReader* r);
uint16_t       nmr_u16(NetMsgReader* r);
uint32_t       nmr_u32(NetMsgReader* r);
void           nmr_skip(NetMsgReader* r, int n);
/* Returns a pointer into the buffer, or 0 if n bytes are not available. */
const uint8_t* nmr_bytes(NetMsgReader* r, int n);
/* Copies the string into out (always NUL terminated, truncated if needed).
 * Returns the length stored in the message, or -1 on error. */
int            nmr_string(NetMsgReader* r, char* out, int outcap);

struct NetMsgWriter {
    uint8_t* buf;
    int      cap;
    int      len;
    int      error;
};

void nmw_init(NetMsgWriter* w, uint8_t* buf, int cap);
void nmw_u8(NetMsgWriter* w, uint8_t v);
void nmw_u16(NetMsgWriter* w, uint16_t v);
void nmw_u32(NetMsgWriter* w, uint32_t v);
void nmw_bytes(NetMsgWriter* w, const uint8_t* p, int n);
void nmw_string(NetMsgWriter* w, const char* s);

#endif /* TIBIAESP_NETMSG_H */
