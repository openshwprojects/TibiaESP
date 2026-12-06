/*
 * player_store.h - Persistent file storage for player character state.
 *
 * Saves and loads character state (stats, skills, vocation, position,
 * temple, quests, equipment and recursive container trees) to/from
 * compact binary files: <players_dir>/<account_number>.dat.
 */
#ifndef TIBIAESP_PLAYER_STORE_H
#define TIBIAESP_PLAYER_STORE_H

#include <stdint.h>
#include "game_session.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize player storage path under base_dir (e.g. data/rookgaard or /littlefs) */
int player_store_init(const char* base_dir);

/* Returns 1 if player store is enabled, 0 otherwise */
int player_store_enabled(void);

/* Check if a character file exists for the given account number */
int player_store_exists(uint32_t account_number);

/* Load a character from disk into world->characters[player_index].
 * Returns 1 on success (file found and loaded), 0 if no file exists or load error. */
int player_store_load(GameWorld* world, uint16_t player_index);

/* Save character state from world->characters[player_index] to disk.
 * Returns 1 on success, 0 on failure. */
int player_store_save(GameWorld* world, uint16_t player_index);

/* Save all active/initialized characters to disk */
int player_store_save_all(GameWorld* world);

/* Delete character save file (used for character reset / death in hardcore mode) */
int player_store_delete(uint32_t account_number);

/* Wipe all persisted player character saves and house_items.dat under players_dir */
void player_store_wipe_all(void);

/* Scoped fast-path after player_store_wipe_all(): skip per-character disk probes
 * until cleared (or until any player_store_save/init occurs). */
void player_store_set_assume_empty(int empty);

/* Deliver an item into a character's depot container on disk (used for offline parcel delivery).
 * Returns 1 on success, 0 on failure. */
int player_store_deliver_depot_item(GameWorld* world, uint32_t account_number, const InventoryItem* item);

/* Persist and restore floor items located inside houses (<players_dir>/house_items.dat). */
int player_store_save_house_items(GameWorld* world);
int player_store_load_house_items(GameWorld* world);

/* Persist and restore loose non-house floor items & lootbags (<players_dir>/world_floor.dat). */
int player_store_save_world_floor(GameWorld* world);
int player_store_load_world_floor(GameWorld* world);

#ifdef __cplusplus
}
#endif

#endif /* TIBIAESP_PLAYER_STORE_H */
