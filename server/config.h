/*
 * config.h - all tweakable settings of the TibiaESP server.
 *
 * Everything is a plain #define so the same file works on a PC build and
 * later on an ESP32 build without any runtime configuration parsing.
 */
#ifndef TIBIAESP_CONFIG_H
#define TIBIAESP_CONFIG_H

/* ---- network ---------------------------------------------------------- */

/* Tibia clients always use 7171 for the login server. The game port is
 * whatever the character list says; 7172 is the usual choice. */
#define LOGIN_PORT              7171
#define GAME_PORT               7172
#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
#define HTTP_PORT               80
#else
#define HTTP_PORT               8080
#endif

/* Address handed to the client in the character list. It must be reachable
 * from the machine running Tibia.exe. */
#define GAME_IP                 "192.168.0.213"

/* Milliseconds to wait for a client's first packet before giving up. */
#define CLIENT_TIMEOUT_MS       5000

/* A client that stops reading must not stall the single-threaded world. */
#define CLIENT_SEND_TIMEOUT_MS  100

/* How often the server pings a player in the game world. */
#define PING_INTERVAL_MS        5000

/* Largest packet accepted from a client. Login replies stay tiny, while a
 * populated 18x14 map description needs a larger game output buffer. */
#define MAX_PACKET_IN           1024
#define MAX_LOGIN_PACKET_OUT    2048
#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
#define MAX_GAME_PACKET_OUT     16384
#else
#define MAX_GAME_PACKET_OUT     32768
#endif

/* ---- account and character -------------------------------------------- */

#define GAME_WORLD_NAME         "TibiaESP"
#define PREMIUM_DAYS            0

/* Message of the day shown by the login screen. The client only shows it
 * when MOTD_NUMBER differs from the "LastMotD" value in its Tibia.cfg. */
#define MOTD_NUMBER             1
#define MOTD_TEXT               "Welcome to the TibiaESP login server!"

/* Printed in the game window right after entering the world. */
#define WELCOME_TEXT            "Welcome to TibiaESP and the original Tibia 7.7 map."

/* Accepted client protocol versions (770 = Tibia 7.7 ... 772 = Tibia 7.72). */
#define MIN_CLIENT_VERSION      770
#define MAX_CLIENT_VERSION      772

/* ---- world ------------------------------------------------------------- */

/* Client item id of the ground. 106 is plain grass in the 7.7 client (the
 * CipSoft objects.srv lists it as "grass" with Waypoints=140). */
#define GROUND_ITEM_ID          106
#define GROUND_SPEED            140      /* "waypoints": bigger = slower */
#define GROUND_FLOOR            7        /* surface level */

/* Directory containing origmap/ and dat/objects.srv. The environment
 * variable TIBIAESP_MAP_ROOT can override this without rebuilding. */
#define WORLD_MAP_ROOT          "data/realots-map"
#define WORLD_MAP_ROOT_FROM_SERVER "../data/realots-map"

/* Original map.dat NewbieStart, in Rookgaard. */
#define START_X                 32097
#define START_Y                 32219

/* Shared fixed bounds for the Rookgaard-only data indexes. */
#define ROOKGAARD_MIN_X         31950
#define ROOKGAARD_MAX_X         32200
#define ROOKGAARD_MIN_Y         32050
#define ROOKGAARD_MAX_Y         32300

/* ---- player ------------------------------------------------------------ */

#define PLAYER_LOOKTYPE         128      /* citizen outfit */
#define PLAYER_SPEED            220      /* level 1 base speed */
#define PLAYER_HEALTH           185
#define PLAYER_MANA             100
#define PLAYER_LEVEL            1
#define PLAYER_SOUL             100

/* ---- crypto ------------------------------------------------------------ */

/* RSA key the client was built/patched with.
 *   - undefined : CipSoft's original 7.7 key (unpatched client; this is
 *                 the key the attached "Tibia 7.7" client carries).
 *   - defined   : the classic OpenTibia key (clients patched by an OT
 *                 "IP changer" tool). */
/* #define RSA_USE_OTSERV_KEY */

#endif /* TIBIAESP_CONFIG_H */
