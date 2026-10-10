/*
 * config.h - all tweakable settings of the TibiaESP login server.
 *
 * Everything is a plain #define so the same file works on a PC build and
 * later on an ESP32 build without any runtime configuration parsing.
 */
#ifndef TIBIAESP_CONFIG_H
#define TIBIAESP_CONFIG_H

/* TCP port the login server listens on. Tibia clients always use 7171. */
#define LOGIN_PORT              7171

/* The one test account this server accepts. Everything else is rejected. */
#define TEST_ACCOUNT_NUMBER     1234u
#define TEST_ACCOUNT_PASSWORD   "1234"

/* What we tell the client about the game world. After the player picks a
 * character the client connects to GAME_IP:GAME_PORT (game server, not
 * implemented yet). */
#define GAME_WORLD_NAME         "TibiaESP"
#define GAME_IP                 "192.168.0.213"
#define GAME_PORT               7172
#define TEST_CHARACTER_NAME     "Test"
#define PREMIUM_DAYS            0

/* Message of the day. The client only shows it when MOTD_NUMBER differs
 * from the "LastMotD" value stored in its Tibia.cfg. */
#define MOTD_NUMBER             1
#define MOTD_TEXT               "Welcome to the TibiaESP login server!"

/* Accepted client protocol versions (770 = Tibia 7.7 ... 772 = Tibia 7.72). */
#define MIN_CLIENT_VERSION      770
#define MAX_CLIENT_VERSION      772

/* RSA key the client was built/patched with.
 *   - undefined : CipSoft's original 7.7 key (unpatched client; this is
 *                 the key the attached "Tibia 7.7" client carries).
 *   - defined   : the classic OpenTibia key (clients patched by an OT
 *                 "IP changer" tool). */
/* #define RSA_USE_OTSERV_KEY */

/* Largest packet we are willing to read from a client. The real login
 * packet is 145 bytes. */
#define LOGIN_MAX_PACKET        1024

/* Seconds to wait for the client's login packet before giving up. */
#define CLIENT_TIMEOUT_MS       5000

#endif /* TIBIAESP_CONFIG_H */
