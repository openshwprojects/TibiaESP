/*
 * houses.h - House system core & door access management
 */
#ifndef TIBIAESP_HOUSES_H
#define TIBIAESP_HOUSES_H

#include <stdint.h>
#include <stddef.h>

#define MAX_HOUSES              900
#define MAX_HOUSE_FIELDS        40960
#define MAX_HOUSE_NAME_LEN      32
#define MAX_HOUSE_OWNER_LEN     32
#define MAX_HOUSE_GUESTS        8
#define MAX_HOUSE_SUBOWNERS     4
#define MAX_HOUSE_DOORS         2
#define MAX_DOOR_TEXT_LEN       128

/* NameDoor Item IDs in 7.72 */
#define ITEM_HOUSE_DOOR_CLOSED  1640
#define ITEM_HOUSE_DOOR_OPEN    1641

struct HouseFieldEntry {
    uint16_t x;
    uint16_t y;
    uint8_t  z;
    uint8_t  pad;
    uint16_t house_index;
};

struct HouseDoor {
    uint16_t x;
    uint16_t y;
    uint8_t  z;
    uint16_t closed_id;
    uint16_t open_id;
    char     allowed_names[MAX_DOOR_TEXT_LEN];
};

struct House {
    uint32_t id;
    char     name[MAX_HOUSE_NAME_LEN];
    char     owner[MAX_HOUSE_OWNER_LEN];
    uint32_t price;
    uint32_t rent;
    uint32_t paid_until;
    uint16_t exit_x;
    uint16_t exit_y;
    uint8_t  exit_z;
    uint8_t  door_count;
    HouseDoor doors[MAX_HOUSE_DOORS];
    uint8_t  subowner_count;
    char     subowners[MAX_HOUSE_SUBOWNERS][MAX_HOUSE_OWNER_LEN];
    uint8_t  guest_count;
    char     guests[MAX_HOUSE_GUESTS][MAX_HOUSE_OWNER_LEN];
    uint16_t tile_count;
    uint16_t min_x;
    uint16_t max_x;
    uint16_t min_y;
    uint16_t max_y;
    uint8_t  min_z;
    uint8_t  max_z;
};

/* Lifecycle & persistence */
void houses_init(const char* data_dir);
/* Same as houses_init, but reads/writes owners.dat below state_dir. */
void houses_init_with_state(const char* data_dir, const char* state_dir);
int  houses_save(void);
int  houses_load(void);
void houses_set_batch_mode(int batch);
void houses_wipe_owners(void);
int  houses_count(void);
int  houses_owned_count(void);
/* 1 when the static house table came from houses_idx.bin (ESP32 boot cache) */
int  houses_loaded_from_cache(void);
House* house_get_by_index(int index);

/* House querying */
House*   house_find_by_id(uint32_t id);
House*   house_find_by_tile(int x, int y, int z);
House*   house_find_by_door(int x, int y, int z, int* door_index);
House*   house_find_facing(int player_x, int player_y, int player_z, uint8_t player_dir);
int      house_is_tile_inside(int x, int y, int z);

/* Access rights */
int  house_is_owner(const House* h, const char* player_name);
int  house_is_subowner(const House* h, const char* player_name);
int  house_is_guest(const House* h, const char* player_name);
int  house_can_open_door(const House* h, int door_idx, const char* player_name);

/* House management actions */
int  house_buy(House* h, const char* player_name);
int  house_transfer(House* h, const char* current_owner, const char* new_owner);
int  house_leave(House* h, const char* current_owner);
int  house_set_guests_string(House* h, const char* guest_names);
int  house_set_subowners_string(House* h, const char* subowner_names);
int  house_set_door_string(House* h, int door_idx, const char* door_names);
void house_get_guests_string(const House* h, char* out_buf, size_t out_cap);
void house_get_subowners_string(const House* h, char* out_buf, size_t out_cap);
void house_get_door_string(const House* h, int door_idx, char* out_buf, size_t out_cap);

#endif /* TIBIAESP_HOUSES_H */
