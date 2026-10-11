/*
 * monster_catalog.h - lazy, fixed-memory loader for original .mon files.
 *
 * monster_catalog_init() indexes only the small identity header of each
 * definition.  The complete definition is parsed on first lookup and remains
 * cached for the lifetime of the catalogue.
 */
#ifndef TIBIAESP_MONSTER_CATALOG_H
#define TIBIAESP_MONSTER_CATALOG_H

#include <stdint.h>

#define MONSTER_CATALOG_MAX_MONSTERS 256
#define MONSTER_CATALOG_MAX_LOOT      64
#define MONSTER_CATALOG_NAME_CAPACITY 32
#define MONSTER_CATALOG_ARTICLE_CAPACITY 4
#define MONSTER_HOME_CATALOG_MAX_HOMES 512

enum MonsterBloodType {
    MONSTER_BLOOD_NONE,
    MONSTER_BLOOD_BLOOD,
    MONSTER_BLOOD_SLIME,
    MONSTER_BLOOD_BONES,
    MONSTER_BLOOD_FIRE,
    MONSTER_BLOOD_ENERGY
};

/* These are the fifteen skill names accepted by the original race loader. */
enum MonsterSkillKind {
    MONSTER_SKILL_HIT_POINTS,
    MONSTER_SKILL_GO_STRENGTH,
    MONSTER_SKILL_CARRY_STRENGTH,
    MONSTER_SKILL_FIST_FIGHTING,
    MONSTER_SKILL_CLUB_FIGHTING,
    MONSTER_SKILL_SWORD_FIGHTING,
    MONSTER_SKILL_AXE_FIGHTING,
    MONSTER_SKILL_DISTANCE_FIGHTING,
    MONSTER_SKILL_SHIELDING,
    MONSTER_SKILL_FISHING,
    MONSTER_SKILL_MAGIC_LEVEL,
    MONSTER_SKILL_MANA,
    MONSTER_SKILL_LEVEL,
    MONSTER_SKILL_SOUL_POINTS,
    MONSTER_SKILL_EATING,
    MONSTER_SKILL_COUNT
};

struct MonsterOutfitDefinition {
    uint16_t look_type;
    uint16_t look_item;
    uint8_t colors[4];             /* head, body, legs, feet */
};

struct MonsterSkillDefinition {
    uint8_t present;
    int32_t actual;
    int32_t minimum;
    int32_t maximum;
    int32_t next_level;
    int32_t factor_percent;
    int32_t add_level;
};

struct MonsterLootDefinition {
    uint16_t object_id;            /* original Tibia client TypeID */
    uint16_t maximum;
    uint16_t probability;          /* original 0..1000 scale */
};

struct MonsterDefinition {
    uint16_t race_number;
    char name[MONSTER_CATALOG_NAME_CAPACITY];
    char article[MONSTER_CATALOG_ARTICLE_CAPACITY];
    MonsterOutfitDefinition outfit;
    uint16_t male_corpse;
    uint16_t female_corpse;
    uint8_t blood;
    uint32_t experience;
    uint32_t summon_cost;
    int32_t flee_threshold;
    int32_t attack;
    int32_t defend;
    int32_t armor;
    int32_t lose_target;
    int32_t strategy[4];

    MonsterSkillDefinition skills[MONSTER_SKILL_COUNT];

    /* Frequently used values derived exactly from the skill records. */
    int32_t hit_points;
    int32_t max_hit_points;
    int32_t go_strength;
    int32_t speed;                 /* GoStrength * 2 + 80 */
    int32_t fist_fighting;

    uint8_t loot_count;
    MonsterLootDefinition loot[MONSTER_CATALOG_MAX_LOOT];
};

/* The embedded build only keeps the Rookgaard subset of monster.db.  The
 * records are immutable source data; per-home timers and active counts live
 * in GameWorld so restarting a world does not require reparsing the file. */
struct MonsterHomeDefinition {
    uint16_t race_number;
    uint16_t x;
    uint16_t y;
    uint8_t z;
    uint8_t radius;
    uint8_t maximum;
    uint16_t regeneration_seconds;
};

/* map_root is the same directory passed to world_map_init(), i.e. the
 * directory containing mon/, origmap/, and dat/. */
int monster_catalog_init(const char* map_root);
int monster_catalog_ready(void);
unsigned monster_catalog_count(void);
unsigned monster_catalog_loaded_count(void);

/* Lookups are case-insensitive.  Name lookup accepts both the Name property
 * ("cave rat") and its file stem ("caverat").  A successful first lookup
 * parses and permanently caches that definition. */
const MonsterDefinition* monster_catalog_find_name(const char* name);
const MonsterDefinition* monster_catalog_find_race(uint16_t race_number);

/* Index the original dat/monster.db and retain only the bounded Rookgaard
 * region.  Complete .mon definitions remain lazy and are loaded only when a
 * home first needs to materialize a creature. */
int monster_home_catalog_init(const char* map_root);
int monster_home_catalog_ready(void);
unsigned monster_home_catalog_count(void);
const MonsterHomeDefinition* monster_home_catalog_at(unsigned index);

/* A canonical rat used only when the data directory is unavailable. */
const MonsterDefinition* monster_catalog_fallback(void);

/* Empty after a successful operation; otherwise a stable diagnostic string. */
const char* monster_catalog_last_error(void);

#endif /* TIBIAESP_MONSTER_CATALOG_H */
