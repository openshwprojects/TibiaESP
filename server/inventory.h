/*
 * inventory.h - compact sample equipment and container model.
 *
 * Item trees are immutable tables. A session only stores which container is
 * shown in each of the client's 16 container windows, so opening bags needs
 * no allocation or item copying.
 */
#ifndef TIBIAESP_INVENTORY_H
#define TIBIAESP_INVENTORY_H

#include <stdint.h>

#include "netmsg.h"

#define INVENTORY_FIRST_SLOT       1
#define INVENTORY_LAST_SLOT       10
#define INVENTORY_WINDOW_COUNT    16
#define INVENTORY_CONTAINER_COUNT  2
#define INVENTORY_CONTAINER_MAX   20
#define INVENTORY_NO_CONTAINER  0xFF

enum InventoryItemKind {
    INVENTORY_ITEM_PLAIN,
    INVENTORY_ITEM_STACKABLE,
    INVENTORY_ITEM_FLUID
};

struct InventoryItem {
    uint8_t type;            /* index in the immutable item-type table */
    uint8_t subtype;         /* stack count or fluid type, when required */
    uint8_t container;       /* container table index or NO_CONTAINER */
};

struct InventoryState {
    InventoryItem slots[INVENTORY_LAST_SLOT + 1];
    InventoryItem containers[INVENTORY_CONTAINER_COUNT][INVENTORY_CONTAINER_MAX];
    uint8_t container_sizes[INVENTORY_CONTAINER_COUNT];
    uint8_t open[INVENTORY_WINDOW_COUNT];
};

void inventory_state_init(InventoryState* state);

/* Append slots 1..10 to the initial login packet. */
void inventory_write_initial(const InventoryState* state, NetMsgWriter* w);

/* Wire helpers shared by floor-item updates. */
void inventory_write_item(NetMsgWriter* w, const InventoryItem* item);
void inventory_write_state(const InventoryState* state, NetMsgWriter* w);
int inventory_item_is_stackable(const InventoryItem* item);

/* Find an item at an inventory/container protocol position. */
const InventoryItem* inventory_find(const InventoryState* state,
                                    uint16_t x, uint16_t y, uint8_t z);

/* Open the container at a validated source position in window_id. */
int inventory_open(InventoryState* state, NetMsgWriter* w,
                   uint16_t x, uint16_t y, uint8_t z,
                   uint16_t sprite_id, uint8_t window_id);

/* Close, navigate to the parent, or resend one client container window. */
void inventory_close(InventoryState* state, uint8_t window_id);
int inventory_up(InventoryState* state, NetMsgWriter* w, uint8_t window_id);
int inventory_refresh(const InventoryState* state, NetMsgWriter* w, uint8_t window_id);

/*
 * Validate and apply client opcode 0x78, then append a synchronized view.
 * Returns 1 when applied, -1 when a valid move was rejected (the view is
 * resynchronized), and 0 for a malformed or stale request.
 */
int inventory_move(InventoryState* state, NetMsgWriter* w,
                   uint16_t from_x, uint16_t from_y, uint8_t from_z,
                   uint16_t sprite_id, uint8_t from_stackpos,
                   uint16_t to_x, uint16_t to_y, uint8_t to_z,
                   uint8_t count);

/* Transfer one item (or part of a stack) across the inventory/world boundary.
 * Both functions append a synchronized inventory view on success. */
int inventory_take(InventoryState* state, NetMsgWriter* w,
                   uint16_t from_x, uint16_t from_y, uint8_t from_z,
                   uint16_t sprite_id, uint8_t count, InventoryItem* taken);
int inventory_put(InventoryState* state, NetMsgWriter* w,
                  uint16_t to_x, uint16_t to_y, uint8_t to_z,
                  const InventoryItem* item);

/*
 * Consume one food item at a validated protocol position. available_seconds
 * is the remaining room in the player's food condition. Returns 1 when eaten,
 * -1 when the player is too full, and 0 when the item is not usable food.
 */
int inventory_eat(InventoryState* state, NetMsgWriter* w,
                  uint16_t x, uint16_t y, uint8_t z, uint16_t sprite_id,
                  uint16_t available_seconds, uint16_t* food_seconds,
                  const char** sound);

uint16_t inventory_client_id(const InventoryItem* item);

/* Produce a traditional "You see ..." line for inventory items. */
void inventory_look_text(const InventoryItem* item, char* out, int outcap);

#endif /* TIBIAESP_INVENTORY_H */
