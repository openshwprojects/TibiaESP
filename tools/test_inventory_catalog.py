#!/usr/bin/env python3
"""Regression tests for objects.srv-backed inventory metadata and weight."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]
SERVER_ROOT = REPO_ROOT / "server"
MAP_ROOT = REPO_ROOT / "data" / "realots-map"


def run_checked(command, **kwargs):
    try:
        return subprocess.run(command, check=True, **kwargs)
    except subprocess.CalledProcessError as exc:
        raise RuntimeError("Inventory harness failed (exit %s):\n%s\n%s" %
                           (exc.returncode, exc.stdout or "", exc.stderr or "")) from exc


HARNESS_SOURCE = r"""
#include "inventory.h"
#include "combat_model.h"
#include "monster_catalog.h"
#include "world_map.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>

static InventoryItem make_item(unsigned id, unsigned subtype)
{
    InventoryItem item;
    if (!inventory_make_item((uint16_t)id, (uint8_t)subtype, &item)) {
        std::exit(10);
    }
    return item;
}

static unsigned used_containers(const InventoryStore* store)
{
    unsigned count = 0;
    for (unsigned i = 0; i < INVENTORY_CONTAINER_COUNT; ++i) {
        count += store->containers[i].used != 0;
    }
    return count;
}

struct PlaySupplies {
    unsigned containers, items, heals, attacks, antidotes, mana, area;
    unsigned heal_charges, attack_charges, tool_mask, ammunition, rings, healing_packs;
    unsigned valid;
    uint8_t visited[INVENTORY_CONTAINER_COUNT];
};

static void inspect_play_item(const InventoryStore* store, const InventoryItem* item,
                              unsigned level, unsigned ammo_type,
                              PlaySupplies* supplies)
{
    if (item->container < INVENTORY_CONTAINER_COUNT) {
        const InventoryContainer* container = &store->containers[item->container];
        if (supplies->visited[item->container] || !container->used ||
            container->size > INVENTORY_CONTAINER_MAX ||
            container->size > world_map_container_capacity(item->type)) {
            supplies->valid = 0;
            return;
        }
        supplies->visited[item->container] = 1;
        ++supplies->containers;
        int full_healing = container->size == INVENTORY_CONTAINER_MAX;
        for (unsigned i = 0; i < container->size; ++i)
            full_healing &= container->items[i].type == (level < 25 ? 3152 : 3160);
        supplies->healing_packs += full_healing;
        for (unsigned i = 0; i < container->size; ++i)
            inspect_play_item(store, &container->items[i], level, ammo_type, supplies);
        return;
    }
    ++supplies->items;
    if (item->type >= 3148 && item->type <= 3203)
        supplies->valid &= item->subtype > 0;
    if (item->type == (level < 25 ? 3152 : 3160)) {
        ++supplies->heals;
        supplies->heal_charges += item->subtype;
    }
    if (item->type == (level < 15 ? 3174 : 3198) || item->type == 3155 ||
        item->type == 3191 || item->type == 3200) {
        ++supplies->attacks;
        supplies->attack_charges += item->subtype;
    }
    supplies->antidotes += item->type == 3153;
    supplies->mana += item->type == 2874 && item->subtype == LIQUID_MANA;
    supplies->area += item->type == 3191 || item->type == 3200;
    if (ammo_type && item->type == ammo_type)
        supplies->ammunition += item->subtype;
    WorldMapEquipmentInfo equipment;
    if (world_map_item_equipment_info(item->type, &equipment) &&
        equipment.body_position == 9) ++supplies->rings;
    switch (item->type) {
    case 3003: supplies->tool_mask |= 1; break;
    case 3457: supplies->tool_mask |= 2; break;
    case 3046: case 3047: supplies->tool_mask |= 4; break;
    case 3035: supplies->tool_mask |= 8; break;
    case 3725: supplies->tool_mask |= 16; break;
    case 3148: supplies->tool_mask |= 32; break;
    case 3051: case 3052: case 3088: case 3089: case 3098: case 3100:
        supplies->tool_mask |= 64; break;
    }
}

static void test_play_loadouts(uint32_t capacity = 0)
{
    static InventoryStore store;
    static InventoryStore before;
    inventory_store_init(&store);
    InventoryState original;
    if (!inventory_state_init(&original, &store)) std::exit(13);
    const uint32_t original_weight = inventory_total_weight(&original);
    const unsigned baseline = used_containers(&store);
    const unsigned levels[] = {8, 14, 15, 19, 20, 24, 25, 39, 40,
                               44, 45, 79, 80, 119, 120, 500};
    unsigned built = 0;
    int all_weight_ok = 1, all_equipment_ok = 1, all_supplies_ok = 1, all_cleanup_ok = 1;
    unsigned errors_reported = 0;
    unsigned variants = 0;
    uint16_t first_helmet = 0;
    unsigned supply_items[2][3] = {{0, 0, 0}, {0, 0, 0}};
    unsigned mana_totals[3] = {0, 0, 0};
    unsigned heal_totals[3] = {0, 0, 0};
    unsigned attack_totals[3] = {0, 0, 0};
    int extended_supplies = 1;
    for (unsigned n = 0; n < sizeof(levels) / sizeof(levels[0]); ++n) {
        for (unsigned vocation = 1; vocation <= 8; ++vocation) {
            for (unsigned seed = 0; seed < 4; ++seed) {
                int weight_ok = 1, equipment_ok = 1, supplies_ok = 1, cleanup_ok = 1;
                InventoryState kit;
                if (!inventory_build_play_loadout(&kit, &store,
                    (uint16_t)levels[n], (uint8_t)vocation, seed, capacity)) {
                    std::cerr << "loadout failed: " << levels[n] << ','
                              << vocation << ',' << seed << ",fixed_capacity="
                              << capacity << '\n';
                    continue;
                }
                ++built;
                if (n == 0 && vocation == 1) {
                    if (!seed) first_helmet = kit.slots[1].type;
                    variants += kit.slots[1].type != first_helmet;
                }
                const uint32_t kit_capacity = capacity ? capacity :
                    combat_capacity_hundredths(levels[n], (uint8_t)vocation, 400, 10);
                const uint32_t kit_weight = inventory_total_weight(&kit);
                weight_ok &= kit_weight <= kit_capacity * 95u / 100u &&
                             (capacity || kit_weight >= kit_capacity * 9u / 10u);
                const InventoryCombatStats combat = inventory_combat_stats(&kit);
                const int paladin = (vocation - 1u) % 4u == 1;
                const unsigned family = (vocation - 1u) % 4u < 2
                    ? (vocation - 1u) % 4u : 2;
                equipment_ok &= combat.attack > 0 &&
                    (paladin ? combat.range > 1 && !combat.has_shield
                             : combat.range == 1 && combat.has_shield);
                for (unsigned slot = 1; slot <= 8; ++slot) {
                    if (slot == 3 || slot == 5 || slot == 6) continue;
                    WorldMapEquipmentInfo info;
                    equipment_ok &= world_map_item_equipment_info(
                        kit.slots[slot].type, &info) && info.body_position == slot;
                }
                WorldMapEquipmentInfo weapon;
                equipment_ok &= world_map_item_equipment_info(
                    kit.slots[5].type, &weapon) &&
                    (paladin || !(weapon.flags & WORLD_MAP_EQUIPMENT_CLOTHES));
                WorldMapEquipmentInfo ring;
                equipment_ok &= world_map_item_equipment_info(kit.slots[9].type, &ring) &&
                    ring.body_position == 9 && (levels[n] < 40 ?
                        kit.slots[9].type == ITEM_LIFE_RING ||
                        kit.slots[9].type == ITEM_LIFE_RING_ACTIVE :
                        kit.slots[9].type == ITEM_RING_OF_HEALING ||
                        kit.slots[9].type == ITEM_RING_OF_HEALING_ACTIVE);
                uint8_t light_color = 0;
                equipment_ok &= paladin || (kit.slots[10].type == 3047 &&
                    inventory_equipped_light(&kit, &light_color) == 8 &&
                    light_color == 209 && kit.slots[10].expires_at_ms != 0);
                PlaySupplies supplies;
                std::memset(&supplies, 0, sizeof(supplies));
                supplies.valid = 1;
                inspect_play_item(&store, &kit.slots[3], levels[n],
                                  paladin ? kit.slots[10].type : 0, &supplies);
                const unsigned spare_rings = supplies.rings;
                if (kit.slots[9].type)
                    inspect_play_item(&store, &kit.slots[9], levels[n], 0, &supplies);
                if (!paladin) supplies.tool_mask |= 4;
                supplies_ok &= supplies.valid && supplies.containers >= 3 &&
                    supplies.containers <= 320 && supplies.heals >= 2 &&
                    supplies.heal_charges == supplies.heals && supplies.attacks >= 1 &&
                    supplies.antidotes >= 1 && supplies.mana >= 3 &&
                    supplies.tool_mask == 127 &&
                    spare_rings >= (capacity ? 1u : levels[n] < 120 ? 2u : 8u) &&
                    (!paladin || supplies.ammunition >=
                        (capacity || levels[n] < 20 ? 30u : 50u)) &&
                    (family < 2 || levels[n] < 25 || supplies.area >= 1);
                if (!capacity && levels[n] >= 25) {
                    const int high_level = levels[n] >= 120;
                    supplies_ok &= supplies.heals >= (high_level ? 40u : 10u) &&
                        supplies.mana >= (high_level ? 40u : 10u) &&
                        (family != 0 || supplies.healing_packs >= (high_level ? 3u : 1u)) &&
                        (!paladin || supplies.ammunition >= (high_level ? 800u : 150u)) &&
                        (family != 2 || supplies.attacks >= (high_level ? 80u : 12u));
                }
                if (!capacity && (levels[n] == 25 || levels[n] == 500)) {
                    supply_items[levels[n] == 500][family] += supplies.items;
                    if (levels[n] == 500) {
                        extended_supplies &= supplies.containers >= 8;
                        mana_totals[family] += supplies.mana;
                        heal_totals[family] += supplies.heal_charges;
                        attack_totals[family] += supplies.attack_charges;
                    }
                }
                cleanup_ok &= used_containers(&store) == baseline + supplies.containers &&
                              inventory_total_weight(&original) == original_weight;
                inventory_state_clear(&kit);
                cleanup_ok &= used_containers(&store) == baseline;
                if ((!weight_ok || !equipment_ok || !supplies_ok || !cleanup_ok) &&
                    errors_reported++ < 20) {
                    std::cerr << "invalid kit level=" << levels[n] << " voc=" << vocation
                              << " seed=" << seed << " fixed_capacity=" << capacity
                              << " flags(weight/equipment/supplies/cleanup)=" << weight_ok
                              << equipment_ok << supplies_ok << cleanup_ok
                              << " weight=" << kit_weight << '/' << kit_capacity
                              << " containers=" << supplies.containers << " heals=" << supplies.heals
                              << " heal_charges=" << supplies.heal_charges << " mana=" << supplies.mana
                              << " healing_packs=" << supplies.healing_packs
                              << " attacks=" << supplies.attacks << " ammo=" << supplies.ammunition
                              << " spare_rings=" << spare_rings << " tools=" << supplies.tool_mask << '\n';
                }
                all_weight_ok &= weight_ok;
                all_equipment_ok &= equipment_ok;
                all_supplies_ok &= supplies_ok;
                all_cleanup_ok &= cleanup_ok;
            }
        }
    }
    std::cout << (capacity ? "play_kits_fixed=" : "play_kits=")
              << built << ',' << all_weight_ok << ','
              << all_equipment_ok << ',' << all_supplies_ok << ',' << all_cleanup_ok
              << ',' << (variants > 0) << '\n';
    if (!capacity) {
        int growing = 1;
        for (unsigned family = 0; family < 3; ++family)
            growing &= supply_items[1][family] >= supply_items[0][family] * 2u;
        /* Compare fractions: knights have more carrying capacity, and there
         * are twice as many mage aliases as knight/paladin aliases. */
        const int specialized =
            (uint64_t)mana_totals[2] * supply_items[1][0] >
                (uint64_t)mana_totals[0] * supply_items[1][2] &&
            (uint64_t)heal_totals[0] * supply_items[1][2] >
                (uint64_t)heal_totals[2] * supply_items[1][0] &&
            (uint64_t)attack_totals[2] * supply_items[1][0] >
                (uint64_t)attack_totals[0] * supply_items[1][2];
        std::cout << "play_supply_scale=" << extended_supplies << ','
                  << growing << ',' << specialized << '\n';
    }

    InventoryState output;
    std::memset(&output, 0xA5, sizeof(output));
    InventoryState output_before = output;
    before = store;
    int invalid_ok = !inventory_build_play_loadout(&output, &store, 7, 1, 0) &&
        !inventory_build_play_loadout(&output, &store, 501, 1, 0) &&
        !inventory_build_play_loadout(&output, &store, 25, 0, 0) &&
        !inventory_build_play_loadout(&output, &store, 25, 9, 0) &&
        !inventory_build_play_loadout(&output, &store, 25, 1, 0, 1) &&
        !std::memcmp(&output, &output_before, sizeof(output)) &&
        !std::memcmp(&store, &before, sizeof(store));
    int rollback_ok = 1;
    inventory_state_clear(&original);
    InventoryState largest;
    if (!inventory_build_play_loadout(&largest, &store, 500, 5, 0, capacity))
        std::exit(14);
    const unsigned needed_containers = used_containers(&store);
    inventory_state_clear(&largest);
    unsigned failures = 0, successes = 0;
    for (unsigned free_slots = 0; free_slots <= needed_containers; ++free_slots) {
        inventory_store_init(&store);
        for (unsigned i = free_slots; i < INVENTORY_CONTAINER_COUNT; ++i) {
            store.containers[i].used = 1;
            store.containers[i].item_type = 2854;
        }
        before = store;
        output = output_before;
        if (inventory_build_play_loadout(&output, &store, 500, 5, 0, capacity)) {
            ++successes;
            inventory_state_clear(&output);
        } else {
            ++failures;
            rollback_ok &= !std::memcmp(&output, &output_before, sizeof(output));
        }
        rollback_ok &= !std::memcmp(&store, &before, sizeof(store));
    }
    rollback_ok &= failures > 0 && successes > 0;
    std::cout << (capacity ? "play_atomic_fixed=" : "play_atomic=")
              << invalid_ok << ',' << rollback_ok << '\n';
}

int main(int argc, char** argv)
{
    if ((argc != 2 && argc != 3) || !world_map_init(argv[1], 32097, 32219, 7) ||
        !monster_catalog_init(argv[1])) {
        return 2;
    }
    const MonsterDefinition* human = monster_catalog_find_race(1);
    if (!human || human->attack < 0 || human->defend < 0 || human->armor < 0) {
        return 3;
    }
    inventory_set_race_combat((uint8_t)human->attack,
                              (uint8_t)human->defend,
                              (uint8_t)human->armor);
    std::cout << "inventory_layout=" << sizeof(InventoryItem) << ','
              << sizeof(InventoryContainer) << ',' << sizeof(InventoryStore)
              << '\n';
    test_play_loadouts();
    test_play_loadouts(40000);
    if (argc == 3) return 0;

    WorldMapEquipmentInfo sword;
    WorldMapEquipmentInfo helmet;
    WorldMapEquipmentInfo arrow;
    if (!world_map_item_equipment_info(3264, &sword) ||
        !world_map_item_equipment_info(3351, &helmet) ||
        !world_map_item_equipment_info(3447, &arrow)) {
        return 3;
    }
    std::cout << "sword=" << sword.weight << ','
              << (unsigned)sword.weapon_type << ','
              << (unsigned)sword.attack << ',' << (unsigned)sword.defense
              << ',' << sword.flags << '\n';
    std::cout << "helmet=" << helmet.weight << ','
              << (unsigned)helmet.body_position << ','
              << (unsigned)helmet.armor << ',' << helmet.flags << '\n';
    std::cout << "arrow=" << arrow.weight << ','
              << (unsigned)arrow.attack << ','
              << (unsigned)arrow.ammo_type << ',' << arrow.flags << '\n';
    std::cout << "containers="
              << (unsigned)world_map_container_capacity(2853) << ','
              << (unsigned)world_map_container_capacity(2854) << '\n';
    std::cout << "text_ranges="
              << (unsigned)world_map_item_read_range(2012) << ','
              << (unsigned)world_map_item_read_range(2597) << ','
              << (unsigned)world_map_item_read_range(2816) << '\n';
    int8_t dx = 0;
    int8_t dy = 0;
    int8_t dz = 0;
    int trapdoor = world_map_collision_displacement(411, &dx, &dy, &dz);
    std::cout << "trapdoor_move=" << trapdoor << ',' << (int)dx << ','
              << (int)dy << ',' << (int)dz << '\n';
    dx = dy = dz = 0;
    int stair = world_map_collision_displacement(1958, &dx, &dy, &dz);
    std::cout << "stair_move=" << stair << ',' << (int)dx << ','
              << (int)dy << ',' << (int)dz << '\n';

    static InventoryStore store;
    InventoryState state;
    inventory_store_init(&store);
    if (!inventory_state_init(&state, &store)) {
        return 4;
    }
    InventoryCombatStats starter = inventory_combat_stats(&state);
    std::cout << "starter=" << (unsigned)starter.attack_skill << ','
              << (unsigned)starter.defense_skill << ','
              << (unsigned)starter.attack << ','
              << (unsigned)starter.defense << ','
              << (unsigned)starter.armor << ','
              << (unsigned)starter.has_shield << ','
              << (unsigned)starter.range << ','
              << inventory_total_weight(&state) << '\n';

    InventoryItem arrows = make_item(3447, 100);
    std::cout << "partial_weight="
              << inventory_item_complete_weight(&store, &arrows, 20) << '\n';

    InventoryItem berries = make_item(3588, 3);
    uint16_t food_seconds = 0;
    const char* food_sound = 0;
    int remove_food = 0;
    int ate_berry = inventory_consume_food_item(
        &berries, 1200, &food_seconds, &food_sound, &remove_food);
    std::cout << "floor_food=" << ate_berry << ','
              << (unsigned)berries.subtype << ',' << food_seconds << ','
              << remove_food << ','
              << (food_sound && std::strcmp(food_sound, "Munch.") == 0)
              << '\n';

    std::cout << "light_metadata="
              << (unsigned)world_map_item_brightness(2920) << ','
              << (unsigned)world_map_item_light_color(2920) << ','
              << (unsigned)world_map_item_brightness(2921) << ','
              << (unsigned)world_map_item_light_color(2921) << ','
              << (unsigned)world_map_item_brightness(3047) << ','
              << (unsigned)world_map_item_light_color(3047) << '\n';

    InventoryItem torch = make_item(2920, 0);
    int torch_on = inventory_toggle_light_item(&torch, 1000u);
    uint32_t torch_first_deadline = torch.expires_at_ms;
    int torch_off = inventory_toggle_light_item(&torch, 101000u);
    uint16_t torch_paused_type = torch.type;
    uint32_t torch_paused = torch.expires_at_ms;
    int torch_resume = inventory_toggle_light_item(&torch, 201000u);
    uint16_t torch_resumed_type = torch.type;
    uint32_t torch_resumed_deadline = torch.expires_at_ms;
    int torch_early_decay = inventory_decay_item(
        &store, &torch, torch_resumed_deadline - 1u);
    int torch_decay = inventory_decay_item(
        &store, &torch, torch_resumed_deadline);
    std::cout << "torch_chain=" << torch_on << ',' << torch_first_deadline
              << ',' << torch_off << ',' << torch_paused_type << ','
              << torch_paused << ',' << torch_resume << ','
              << torch_resumed_type << ',' << torch_resumed_deadline << ','
              << torch_early_decay << ',' << torch_decay << ',' << torch.type
              << ',' << torch.expires_at_ms << '\n';

    InventoryItem wand = make_item(3046, 0);
    int wand_on = inventory_toggle_light_item(&wand, 2000u);
    uint32_t wand_deadline = wand.expires_at_ms;
    int wand_off = inventory_toggle_light_item(&wand, 1002000u);
    uint16_t wand_paused_type = wand.type;
    uint32_t wand_paused = wand.expires_at_ms;
    int wand_paused_decay = inventory_decay_item(&store, &wand, 4000000u);
    int wand_resume = inventory_toggle_light_item(&wand, 1502000u);
    uint16_t wand_resumed_type = wand.type;
    uint32_t wand_resumed_deadline = wand.expires_at_ms;
    int wand_early_decay = inventory_decay_item(
        &store, &wand, wand_resumed_deadline - 1u);
    int wand_decay = inventory_decay_item(
        &store, &wand, wand_resumed_deadline);
    std::cout << "wand_chain=" << wand_on << ',' << wand_deadline << ','
              << wand_off << ',' << wand_paused_type << ',' << wand_paused
              << ',' << wand_paused_decay << ',' << wand_resume << ','
              << wand_resumed_type << ',' << wand_resumed_deadline << ','
              << wand_early_decay << ',' << wand_decay << ',' << wand.type
              << ',' << wand.expires_at_ms << '\n';

    inventory_state_clear(&state);
    InventoryItem equipped_torch = make_item(2920, 0);
    int equipped_on = inventory_toggle_light_item(&equipped_torch, 3000u);
    int equipped_put = inventory_put(
        &state, 0xFFFF, 10, 0, &equipped_torch);
    uint8_t equipped_color = 0;
    uint8_t equipped_level = inventory_equipped_light(
        &state, &equipped_color);
    std::cout << "equipped_light=" << equipped_on << ',' << equipped_put
              << ',' << (unsigned)equipped_level << ','
              << (unsigned)equipped_color << '\n';
    inventory_state_clear(&state);
    InventoryCombatStats unarmed = inventory_combat_stats(&state);
    std::cout << "unarmed=" << (unsigned)unarmed.attack << ','
              << (unsigned)unarmed.defense << ','
              << (unsigned)unarmed.armor << '\n';
    InventoryItem sword_item = make_item(3264, 0);
    InventoryItem rope = make_item(3003, 0);
    InventoryItem two_handed = make_item(3281, 0);
    InventoryItem shield = make_item(3412, 0);
    InventoryItem spear = make_item(3277, 1);
    std::cout << "slots="
              << inventory_put(&state, 0xFFFF, 1, 0, &sword_item) << ','
              << inventory_put(&state, 0xFFFF, 10, 0, &rope) << ','
              << inventory_put(&state, 0xFFFF, 5, 0, &two_handed) << ','
              << inventory_put(&state, 0xFFFF, 6, 0, &shield) << '\n';

    inventory_state_clear(&state);
    std::cout << "one_weapon="
              << inventory_put(&state, 0xFFFF, 5, 0, &sword_item) << ','
              << inventory_put(&state, 0xFFFF, 6, 0, &spear) << '\n';

    inventory_state_clear(&state);
    InventoryItem bow = make_item(3350, 0);
    InventoryItem ammo = make_item(3447, 20);
    int bow_put = inventory_put(&state, 0xFFFF, 5, 0, &bow);
    int ammo_put = inventory_put(&state, 0xFFFF, 10, 0, &ammo);
    std::cout << "ranged_put=" << bow_put << ',' << ammo_put << '\n';
    InventoryCombatStats ranged = inventory_combat_stats(&state);
    std::cout << "ranged=" << (unsigned)ranged.attack_skill << ','
              << (unsigned)ranged.attack << ','
              << (unsigned)ranged.defense << ','
              << (unsigned)ranged.range << '\n';

    inventory_state_clear(&state);
    InventoryItem reload_bow = make_item(3350, 0);
    InventoryItem wrong_ammo = make_item(3446, 11);
    InventoryItem reserve_ammo = make_item(3447, 37);
    InventoryItem reload_contents[2] = {wrong_ammo, reserve_ammo};
    InventoryItem ammo_bag;
    InventoryItem root_contents[2];
    root_contents[0] = make_item(3003, 0);
    int reload_setup = inventory_make_container(
        &store, 2853, reload_contents, 2, &ammo_bag);
    root_contents[1] = ammo_bag;
    InventoryItem reload_backpack;
    reload_setup &= inventory_make_container(
        &store, 2854, root_contents, 2, &reload_backpack);
    reload_setup &= inventory_put(&state, 0xFFFF, 3, 0, &reload_backpack);
    reload_setup &= inventory_put(&state, 0xFFFF, 5, 0, &reload_bow);
    const uint16_t ammo_bag_handle = ammo_bag.container;
    const uint16_t root_handle = reload_backpack.container;
    const unsigned reload_containers_before = used_containers(&store);
    const uint32_t reload_weight_before = inventory_total_weight(&state);
    const uint32_t arrows_before = inventory_count_item(&state, 3447);
    const uint32_t bolts_before = inventory_count_item(&state, 3446);
    const int reloaded = inventory_reload_ammunition(&state);
    const int occupied_rejected = !inventory_reload_ammunition(&state);
    std::cout << "ammo_reload=" << reload_setup << ',' << reloaded << ','
              << state.slots[10].type << ','
              << (unsigned)state.slots[10].subtype << ','
              << (unsigned)store.containers[ammo_bag_handle].size << ','
              << store.containers[ammo_bag_handle].items[0].type << ','
              << (unsigned)store.containers[ammo_bag_handle].items[0].subtype
              << ',' << (unsigned)store.containers[root_handle].size << ','
              << (used_containers(&store) == reload_containers_before) << ','
              << (inventory_total_weight(&state) == reload_weight_before) << ','
              << (inventory_count_item(&state, 3447) == arrows_before) << ','
              << (inventory_count_item(&state, 3446) == bolts_before) << ','
              << occupied_rejected << '\n';

    /* Malformed persisted/world graphs must remain finite. This combines a
     * duplicate reference with a child-to-parent cycle, then exercises every
     * compact traversal user before releasing the graph. */
    inventory_state_clear(&state);
    const unsigned cycle_baseline = used_containers(&store);
    InventoryItem cycle_gold = make_item(3031, 7);
    InventoryItem cycle_arrows = make_item(3447, 13);
    InventoryItem cycle_children[2] = {cycle_gold, cycle_arrows};
    InventoryItem cycle_bag;
    InventoryItem cycle_root;
    int cycle_setup = inventory_make_container(
        &store, 2853, cycle_children, 2, &cycle_bag);
    InventoryItem duplicate_bags[2] = {cycle_bag, cycle_bag};
    cycle_setup &= inventory_make_container(
        &store, 2854, duplicate_bags, 2, &cycle_root);
    if (cycle_setup) {
        InventoryContainer* cycle_child =
            &store.containers[cycle_bag.container];
        cycle_child->items[cycle_child->size++] = cycle_root;
        state.slots[3] = cycle_root;
        state.slots[5] = reload_bow;
    }
    const uint32_t cycle_weight = inventory_total_weight(&state);
    const int cycle_counts = inventory_count_item(&state, 3031) == 7 &&
        inventory_count_item(&state, 3447) == 13 &&
        inventory_count_money(&state) == 7;
    const int cycle_reload = inventory_reload_ammunition(&state) &&
        state.slots[10].type == 3447 && state.slots[10].subtype == 13;
    const int cycle_delete = inventory_delete_item(&state, 3031, 5) &&
        inventory_count_item(&state, 3031) == 2;
    inventory_state_clear(&state);
    std::cout << "cycle_traversal=" << cycle_setup << ',' << cycle_counts
              << ',' << (cycle_weight > 0 && cycle_weight < 100000u) << ','
              << cycle_reload << ',' << cycle_delete << ','
              << (used_containers(&store) == cycle_baseline) << '\n';

    /* Deleting a container item must retire its complete backing tree. The
     * nested deletion also proves that deferred cleanup does not reset the
     * outer inventory traversal before it finishes. */
    const unsigned delete_baseline = used_containers(&store);
    InventoryItem delete_payload = make_item(3031, 9);
    InventoryItem delete_deep;
    InventoryItem delete_bag;
    InventoryItem delete_root;
    int delete_setup = inventory_make_container(
        &store, 2854, &delete_payload, 1, &delete_deep);
    InventoryItem delete_bag_contents[1] = {delete_deep};
    delete_setup &= inventory_make_container(
        &store, 2853, delete_bag_contents, 1, &delete_bag);
    InventoryItem delete_root_contents[1] = {delete_bag};
    delete_setup &= inventory_make_container(
        &store, 2854, delete_root_contents, 1, &delete_root);
    const uint16_t delete_deep_handle = delete_deep.container;
    const uint16_t delete_bag_handle = delete_bag.container;
    const uint16_t delete_root_handle = delete_root.container;
    if (delete_setup) state.slots[3] = delete_root;
    const int delete_nested = delete_setup &&
        inventory_delete_item(&state, 2853, 1);
    const int delete_nested_released = delete_nested &&
        !store.containers[delete_deep_handle].used &&
        !store.containers[delete_bag_handle].used &&
        store.containers[delete_root_handle].used &&
        store.containers[delete_root_handle].size == 0 &&
        used_containers(&store) == delete_baseline + 1;
    const int delete_direct = delete_nested_released &&
        inventory_delete_item(&state, 2854, 1);
    const int delete_direct_released = delete_direct &&
        state.slots[3].type == 0 &&
        !store.containers[delete_root_handle].used &&
        used_containers(&store) == delete_baseline;
    std::cout << "container_delete_release=" << delete_setup << ','
              << delete_nested << ',' << delete_nested_released << ','
              << delete_direct << ',' << delete_direct_released << '\n';
    inventory_state_clear(&state);

    /* A stale item can retain a handle after that pool slot is reused. Root
     * and child edge type checks must preserve the unrelated live backing. */
    const unsigned mismatch_baseline = used_containers(&store);
    InventoryItem mismatch_payload = make_item(3031, 4);
    InventoryItem live_root;
    int mismatch_setup = inventory_make_container(
        &store, 2854, &mismatch_payload, 1, &live_root);
    const uint16_t live_root_handle = live_root.container;
    InventoryItem stale_root = live_root;
    stale_root.type = 2853;
    inventory_release_item(&store, &stale_root);
    const int stale_root_preserved = mismatch_setup &&
        stale_root.type == 0 &&
        stale_root.container == INVENTORY_NO_CONTAINER &&
        store.containers[live_root_handle].used &&
        store.containers[live_root_handle].item_type == 2854 &&
        store.containers[live_root_handle].size == 1;

    InventoryItem live_child;
    mismatch_setup &= inventory_make_container(
        &store, 2853, &mismatch_payload, 1, &live_child);
    const uint16_t live_child_handle = live_child.container;
    InventoryItem stale_child = live_child;
    stale_child.type = 2854;
    InventoryItem mismatch_parent;
    mismatch_setup &= inventory_make_container(
        &store, 2854, &stale_child, 1, &mismatch_parent);
    const uint16_t mismatch_parent_handle = mismatch_parent.container;
    inventory_release_item(&store, &mismatch_parent);
    const int stale_child_preserved = mismatch_setup &&
        !store.containers[mismatch_parent_handle].used &&
        store.containers[live_child_handle].used &&
        store.containers[live_child_handle].item_type == 2853 &&
        store.containers[live_child_handle].size == 1;
    inventory_release_item(&store, &live_root);
    inventory_release_item(&store, &live_child);
    std::cout << "stale_release_guard=" << mismatch_setup << ','
              << stale_root_preserved << ',' << stale_child_preserved << ','
              << (used_containers(&store) == mismatch_baseline) << '\n';

    inventory_state_clear(&state);
    if (!inventory_state_init(&state, &store)) {
        return 5;
    }
    uint8_t packet[4096];
    NetMsgWriter writer;
    nmw_init(&writer, packet, sizeof(packet));
    if (!inventory_open(&state, &writer, 0xFFFF, 3, 0, 2854, 0)) {
        return 6;
    }
    InventoryItem corpse_contents[1];
    corpse_contents[0] = make_item(3358, 0);
    InventoryItem corpse;
    if (!inventory_make_container(&store, 4240, corpse_contents, 1, &corpse) ||
        !inventory_open_world(&state, &writer, &corpse, 4240, 1)) {
        return 7;
    }
    uint32_t added = 0;
    uint32_t removed = 0;
    int inbound = inventory_move_weight_change(
        &state, 0xFFFF, 0x41, 0, 3358, 0,
        0xFFFF, 0x40, 0xFF, 1, &added, &removed);
    std::cout << "world_in=" << inbound << ',' << added << ',' << removed
              << ',' << inventory_position_is_owned(&state, 0xFFFF, 0x41)
              << ',' << inventory_position_is_owned(&state, 0xFFFF, 0x40)
              << '\n';
    int outbound = inventory_move_weight_change(
        &state, 0xFFFF, 0x40, 0, 3003, 0,
        0xFFFF, 0x41, 0xFF, 1, &added, &removed);
    std::cout << "world_out=" << outbound << ',' << added << ',' << removed
              << '\n';
    inventory_state_clear(&state);
    inventory_release_item(&store, &corpse);

    InventoryItem locker_contents[INVENTORY_CONTAINER_MAX];
    for (unsigned i = 0; i < INVENTORY_CONTAINER_MAX; ++i) {
        locker_contents[i] = make_item(3003, 0);
    }
    InventoryItem locker;
    InventoryItem carried_rope = make_item(3003, 0);
    if (!inventory_make_container(
            &store, 3497, locker_contents, INVENTORY_CONTAINER_MAX, &locker) ||
        !inventory_put(&state, 0xFFFF, 10, 0, &carried_rope)) {
        return 8;
    }
    nmw_init(&writer, packet, sizeof(packet));
    if (!inventory_open_world(&state, &writer, &locker, 3497, 0)) {
        return 9;
    }
    unsigned name_length = (unsigned)packet[4] |
                           ((unsigned)packet[5] << 8);
    unsigned wire_capacity = packet[6 + name_length];
    nmw_init(&writer, packet, sizeof(packet));
    int full_move = inventory_move(
        &state, &writer, 0xFFFF, 10, 0, 3003, 0,
        0xFFFF, 0x40, 0xFF, 1);
    std::cout << "bounded_container="
              << (unsigned)world_map_container_capacity(3497) << ','
              << wire_capacity << ',' << full_move << ','
              << (inventory_find(&state, 0xFFFF, 10, 0) != 0) << ','
              << (unsigned)store.containers[locker.container].size << '\n';
    inventory_state_clear(&state);
    inventory_release_item(&store, &locker);

    InventoryItem outer_corpse;
    InventoryItem inner_corpse;
    if (!inventory_make_container(&store, 4240, 0, 0, &outer_corpse) ||
        !inventory_make_container(&store, 4240, 0, 0, &inner_corpse)) {
        return 10;
    }
    nmw_init(&writer, packet, sizeof(packet));
    if (!inventory_open_world(&state, &writer, &outer_corpse, 4240, 0)) {
        return 11;
    }
    int nested_corpse = inventory_put(
        &state, 0xFFFF, 0x40, 0xFF, &inner_corpse);
    std::cout << "world_non_takeable="
              << world_map_item_is_takeable(inner_corpse.type) << ','
              << nested_corpse << ','
              << (unsigned)store.containers[outer_corpse.container].size
              << '\n';
    inventory_state_clear(&state);
    inventory_release_item(&store, &outer_corpse);

    char first_name[64];
    char cached_name[64];
    char missing_name[64];
    char objects_path[1024];
    char hidden_path[1024];
    std::snprintf(objects_path, sizeof(objects_path),
                  "%s/dat/objects.srv", argv[1]);
    std::snprintf(hidden_path, sizeof(hidden_path),
                  "%s/dat/objects.srv.hidden", argv[1]);
    int first_name_ok = world_map_item_name(
        3497, first_name, sizeof(first_name));
    int hidden = std::rename(objects_path, hidden_path) == 0;
    int cached_name_ok = hidden ? world_map_item_name(
        3497, cached_name, sizeof(cached_name)) : 0;
    int missing_name_ok = hidden ? world_map_item_name(
        3498, missing_name, sizeof(missing_name)) : 1;
    uint16_t missing_action = hidden ? world_map_change_target(1629) : 1;
    int restored = hidden && std::rename(hidden_path, objects_path) == 0;
    uint16_t recovered_action = restored ? world_map_change_target(1629) : 0;
    std::cout << "catalog_io_cache=" << first_name_ok << ',' << hidden << ','
              << cached_name_ok << ','
              << (std::strcmp(first_name, cached_name) == 0) << ','
              << missing_name_ok << ',' << missing_action << ','
              << restored << ',' << recovered_action << '\n';
    if (!restored) {
        return 12;
    }
    return 0;
}
"""


def find_gxx():
    candidates = []
    configured = os.environ.get("CXX")
    if configured:
        candidates.append(shutil.which(configured) or configured)
    candidates.extend((
        shutil.which("g++"),
        Path("C:/msys64/ucrt64/bin/g++.exe"),
        Path("W:/TOOLS/msys64/ucrt64/bin/g++.exe"),
    ))
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return Path(candidate).resolve()
    return None


class InventoryCatalogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = find_gxx()
        if compiler is None:
            raise unittest.SkipTest("g++ is required for inventory tests")
        if not (MAP_ROOT / "dat" / "objects.srv").is_file():
            raise unittest.SkipTest("original objects.srv fixture is required")
        if not (MAP_ROOT / "dat" / "moveuse.dat").is_file():
            raise unittest.SkipTest("original moveuse.dat fixture is required")
        if not (MAP_ROOT / "origmap" / "1003-1006-07.sec").is_file():
            raise unittest.SkipTest("original temple sector fixture is required")
        cls.paths = []
        cls.addClassCleanup(cls._cleanup_paths)
        fixture_root = REPO_ROOT / (
            ".inventory-catalog-%d-%x" % (os.getpid(), id(cls))
        )
        fixture_root.mkdir()
        cls.addClassCleanup(shutil.rmtree, fixture_root, True)
        (fixture_root / "dat").mkdir()
        (fixture_root / "origmap").mkdir()
        (fixture_root / "mon").mkdir()
        shutil.copy2(MAP_ROOT / "dat" / "objects.srv",
                     fixture_root / "dat" / "objects.srv")
        shutil.copy2(MAP_ROOT / "dat" / "moveuse.dat",
                     fixture_root / "dat" / "moveuse.dat")
        shutil.copy2(MAP_ROOT / "origmap" / "1003-1006-07.sec",
                     fixture_root / "origmap" / "1003-1006-07.sec")
        shutil.copy2(MAP_ROOT / "mon" / "human.mon",
                     fixture_root / "mon" / "human.mon")
        source = tempfile.NamedTemporaryFile(
            mode="w", encoding="utf-8", suffix=".cpp", delete=False,
        )
        with source:
            source.write(HARNESS_SOURCE)
        harness = Path(source.name)
        executable = harness.with_suffix(".exe" if os.name == "nt" else ".bin")
        cls.paths.extend((harness, executable))
        environment = os.environ.copy()
        environment["PATH"] = str(compiler.parent) + os.pathsep + environment.get("PATH", "")
        command = [
            str(compiler), "-std=c++98", "-O2", "-Wall", "-Wextra",
            "-pedantic", "-I", str(SERVER_ROOT), str(harness),
            str(SERVER_ROOT / "inventory.cpp"),
            str(SERVER_ROOT / "combat_model.cpp"),
            str(SERVER_ROOT / "monster_catalog.cpp"),
            str(SERVER_ROOT / "world_map.cpp"),
            str(SERVER_ROOT / "netmsg.cpp"),
            str(SERVER_ROOT / "fluids.cpp"),
            str(SERVER_ROOT / "miniz.c"), str(SERVER_ROOT / "net.cpp"),
            "-o", str(executable),
        ] + (["-Wl,--stack,16777216", "-lws2_32"] if os.name == "nt" else [])
        run_checked(command, env=environment,
                    stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        completed = run_checked(
            [str(executable), str(fixture_root)], env=environment,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        cls.values = {}
        cls.diagnostics = completed.stderr
        for line in completed.stdout.splitlines():
            key, raw = line.split("=", 1)
            cls.values[key] = tuple(int(value) for value in raw.split(","))
        espgard = REPO_ROOT / "data" / "espgard"
        if (espgard / "dat" / "objects.srv").is_file():
            completed = run_checked(
                [str(executable), str(espgard), "play-only"],
                env=environment, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                text=True,
            )
            cls.diagnostics += "\nEspgard:\n" + completed.stderr
            for line in completed.stdout.splitlines():
                key, raw = line.split("=", 1)
                cls.values["espgard_" + key] = tuple(int(value) for value in raw.split(","))

    @classmethod
    def _cleanup_paths(cls):
        for path in reversed(getattr(cls, "paths", ())):
            try:
                path.unlink()
            except FileNotFoundError:
                pass

    def test_original_catalog_metadata(self):
        self.assertIn(self.values["inventory_layout"], ((12, 244, 999424), (12, 244, 3997696)))
        self.assertEqual(self.values["sword"][:4], (3500, 1, 14, 12))
        self.assertEqual(self.values["helmet"][:3], (4600, 1, 6))
        self.assertEqual(self.values["arrow"][:3], (70, 25, 2))
        self.assertEqual(self.values["containers"], (8, 20))

    def test_play_loadouts_cover_vocations_level_tiers_supplies_and_capacity(self):
        self.assertEqual(self.values["play_kits"], (512, 1, 1, 1, 1, 1), self.diagnostics)

    def test_play_supplies_expand_with_levels_and_match_vocation(self):
        self.assertEqual(self.values["play_supply_scale"], (1, 1, 1))
        if "espgard_play_supply_scale" in self.values:
            self.assertEqual(self.values["espgard_play_supply_scale"], (1, 1, 1))

    def test_play_loadouts_preserve_output_and_pool_on_failure(self):
        self.assertEqual(self.values["play_atomic"], (1, 1))

    def test_play_loadouts_respect_fixed_custom_world_capacity(self):
        self.assertEqual(self.values["play_kits_fixed"], (512, 1, 1, 1, 1, 0), self.diagnostics)
        if "espgard_play_kits_fixed" in self.values:
            self.assertEqual(self.values["espgard_play_kits_fixed"],
                             (512, 1, 1, 1, 1, 0), self.diagnostics)
            self.assertEqual(self.values["espgard_play_atomic_fixed"], (1, 1))

    def test_original_text_and_collision_action_metadata(self):
        self.assertEqual(self.values["text_ranges"], (5, 4, 1))
        self.assertEqual(self.values["trapdoor_move"], (1, 0, 0, 1))
        self.assertEqual(self.values["stair_move"], (1, 0, -1, -1))

    def test_starter_combat_and_recursive_weight(self):
        self.assertEqual(self.values["starter"], (2, 5, 14, 14, 16, 1, 1, 36940))
        self.assertEqual(self.values["partial_weight"], (1400,))

    def test_floor_food_uses_shared_stack_consumption(self):
        self.assertEqual(self.values["floor_food"], (1, 2, 12, 0, 1))

    def test_portable_light_metadata_toggle_and_decay(self):
        self.assertEqual(self.values["light_metadata"], (0, 215, 7, 206, 8, 209))
        self.assertEqual(
            self.values["torch_chain"],
            (1, 601000, 1, 2920, 500000, 1, 2921, 701000,
             0, 1, 2923, 1001000),
        )
        self.assertEqual(
            self.values["wand_chain"],
            (1, 3002000, 1, 3046, 2000000, 0, 1, 3047,
             3502000, 0, 2, 0, 0),
        )
        self.assertEqual(self.values["equipped_light"], (1, 1, 7, 206))

    def test_classic_slot_rules(self):
        # Wrong body slot rejected; arbitrary takeable item accepted in ammo;
        # a two-handed item blocks the other hand.
        self.assertEqual(self.values["slots"], (0, 1, 1, 0))
        self.assertEqual(self.values["one_weapon"], (1, 0))

    def test_human_unarmed_values_loaded_from_catalog(self):
        self.assertEqual(self.values["unarmed"], (7, 5, 0))

    def test_bow_uses_compatible_ammo_metadata(self):
        self.assertEqual(self.values["ranged_put"], (1, 1))
        self.assertEqual(self.values["ranged"], (4, 25, 0, 6))

    def test_bow_reload_moves_one_compatible_nested_stack_atomically(self):
        self.assertEqual(
            self.values["ammo_reload"],
            (1, 1, 3447, 37, 1, 3446, 11, 2, 1, 1, 1, 1, 1),
        )

    def test_compact_traversal_bounds_duplicate_and_cyclic_container_graphs(self):
        self.assertEqual(self.values["cycle_traversal"], (1, 1, 1, 1, 1, 1))

    def test_container_deletion_releases_nested_and_direct_backing(self):
        self.assertEqual(self.values["container_delete_release"], (1, 1, 1, 1, 1))

    def test_release_rejects_stale_type_mismatched_root_and_child_handles(self):
        self.assertEqual(self.values["stale_release_guard"], (1, 1, 1, 1))

    def test_world_container_weight_boundary(self):
        self.assertEqual(self.values["world_in"], (1, 10000, 0, 0, 1))
        self.assertEqual(self.values["world_out"], (1, 0, 1800))

    def test_catalog_capacity_is_bounded_by_fixed_store(self):
        # The original locker advertises 30 slots, while this fixed-memory
        # build stores 20. Rejection must happen before removing the source.
        self.assertEqual(self.values["bounded_container"], (30, 20, -1, 1, 20))

    def test_world_container_accepts_movable_non_takeable_object(self):
        # Original corpses are movable containers without the Take flag.
        # World-to-world moves must not apply creature carrying restrictions.
        self.assertEqual(self.values["world_non_takeable"], (0, 1, 1))

    def test_catalog_caches_names_and_retries_transient_action_failure(self):
        self.assertEqual(
            self.values["catalog_io_cache"],
            (1, 1, 1, 1, 0, 0, 1, 1630),
        )


if __name__ == "__main__":
    unittest.main()
