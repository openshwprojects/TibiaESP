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

/* Validate and apply client opcode 0x78, then append a synchronized view. */
int inventory_move(InventoryState* state, NetMsgWriter* w,
                   uint16_t from_x, uint16_t from_y, uint8_t from_z,
                   uint16_t sprite_id, uint8_t from_stackpos,
                   uint16_t to_x, uint16_t to_y, uint8_t to_z,
                   uint8_t count);

uint16_t inventory_client_id(const InventoryItem* item);

/* Produce a traditional "You see ..." line for inventory items. */
void inventory_look_text(const InventoryItem* item, char* out, int outcap);

#endif /* TIBIAESP_INVENTORY_H */
