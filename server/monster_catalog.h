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
/* The ESP32 carries one island (Rookgaard has 434 homes); the PC build
 * indexes the whole 7.7 monster.db (9615 homes). */
#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
#define MONSTER_HOME_CATALOG_MAX_HOMES 2048
#else
#define MONSTER_HOME_CATALOG_MAX_HOMES 10240
#endif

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

#define MONSTER_CATALOG_MAX_SPELLS 8
#define MONSTER_CATALOG_MAX_TALK   8
#define MONSTER_CATALOG_TALK_CAPACITY 32

enum MonsterSpellTarget {
    MONSTER_SPELL_TARGET_NONE,
    MONSTER_SPELL_TARGET_VICTIM,
    MONSTER_SPELL_TARGET_DESTINATION,
    MONSTER_SPELL_TARGET_ANGLE,
    MONSTER_SPELL_TARGET_ACTOR,
    MONSTER_SPELL_TARGET_ORIGIN
};

struct MonsterSpellDefinition {
    uint8_t target_type;   /* MONSTER_SPELL_TARGET_* */
    uint8_t range;
    uint8_t missile;
    uint8_t effect;
    uint8_t radius;
    uint16_t damage_type;
    uint16_t min_value;
    uint16_t max_value;
    uint8_t chance;
    uint8_t is_healing;
    uint8_t is_summon;
    uint16_t summon_race;
    uint8_t summon_max;
    uint8_t is_field;
    uint8_t field_type;
    int16_t speed_delta;
    uint8_t is_drunken;
    uint8_t is_outfit;
    uint16_t outfit_looktype;
    uint16_t outfit_lookitem;
    uint16_t duration_sec;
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

    uint8_t distance_fighting;
    uint8_t see_invisible;
    uint8_t immune_poison;
    uint8_t immune_fire;
    uint8_t immune_energy;
    uint8_t immune_paralyze;

    uint8_t spell_count;
    MonsterSpellDefinition spells[MONSTER_CATALOG_MAX_SPELLS];

    uint8_t talk_count;
    char talk_words[MONSTER_CATALOG_MAX_TALK][MONSTER_CATALOG_TALK_CAPACITY];
    uint8_t talk_is_yell[MONSTER_CATALOG_MAX_TALK];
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
extern const MonsterHomeDefinition* g_monster_homes_pub;
extern unsigned g_monster_home_count_pub;

int monster_home_catalog_init(const char* map_root);
static inline int monster_home_catalog_ready(void)
{
    return g_monster_homes_pub != 0;
}
static inline unsigned monster_home_catalog_count(void)
{
    return g_monster_home_count_pub;
}
static inline const MonsterHomeDefinition* monster_home_catalog_at(unsigned index)
{
    return (g_monster_homes_pub && index < g_monster_home_count_pub)
        ? &g_monster_homes_pub[index] : 0;
}
unsigned monster_home_catalog_z_range(uint8_t z, uint16_t min_x, uint16_t max_x,
                                      unsigned* out_end_index);
int monster_home_catalog_chunk_index(const uint16_t** out_head,
                                     const uint16_t** out_next);

/* Pick a hunt from the loaded map's real natural spawn homes.  The callback
 * must find an accessible arrival tile connected to the home; the picker
 * rejects arrivals farther than eight tiles away and nearby stronger homes.
 * Named conservative level tiers prefer the strongest available safe tier,
 * then fall back to weaker monsters on smaller maps.  Unknown monsters and
 * bosses are never selected.  The seed changes the order of candidates.
 * No complete monster definitions are loaded by this operation. */
struct MonsterHuntDestination {
    uint16_t home_index;
    uint16_t race_number;
    uint16_t x;
    uint16_t y;
    uint8_t z;
    uint16_t recommended_level;
};

typedef int (*MonsterHuntArrival)(const MonsterHomeDefinition* home,
                                 void* context, uint16_t* x, uint16_t* y);
int monster_home_catalog_find_hunt(uint16_t level, uint32_t seed,
                                   MonsterHuntArrival arrival, void* context,
                                   MonsterHuntDestination* destination);

/* A canonical rat used only when the data directory is unavailable. */
const MonsterDefinition* monster_catalog_fallback(void);

/* Empty after a successful operation; otherwise a stable diagnostic string. */
const char* monster_catalog_last_error(void);

#endif /* TIBIAESP_MONSTER_CATALOG_H */
