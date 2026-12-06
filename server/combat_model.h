/*
 * combat_model.h - deterministic combat and progression arithmetic.
 *
 * This is a clean-room reconstruction from public GPL OpenTibia-family
 * emulator behaviour.  It intentionally contains no code or data copied
 * from the proprietary/leaked CipSoft server sources.
 *
 * The module owns no state and never calls rand().  Callers supply random
 * samples, which keeps the game loop in control of its PRNG and makes the
 * rules straightforward to unit-test.
 */
#ifndef TIBIAESP_COMBAT_MODEL_H
#define TIBIAESP_COMBAT_MODEL_H

#include <stdint.h>

enum CombatSkill {
    COMBAT_SKILL_FIST = 0,
    COMBAT_SKILL_CLUB = 1,
    COMBAT_SKILL_SWORD = 2,
    COMBAT_SKILL_AXE = 3,
    COMBAT_SKILL_DISTANCE = 4,
    COMBAT_SKILL_SHIELDING = 5,
    COMBAT_SKILL_FISHING = 6,
    COMBAT_SKILL_COUNT = 7
};

/* Values deliberately match the fight-mode byte sent by the 7.7 client. */
enum CombatFightMode {
    COMBAT_FIGHT_ATTACK = 1,
    COMBAT_FIGHT_BALANCED = 2,
    COMBAT_FIGHT_DEFENSIVE = 3
};

enum CombatBlockType {
    COMBAT_BLOCK_NONE = 0,
    COMBAT_BLOCK_DEFENSE = 1,
    COMBAT_BLOCK_ARMOR = 2
};

struct CombatRandomRolls {
    uint32_t attack_a;
    uint32_t attack_b;
    uint32_t defense_a;
    uint32_t defense_b;
    uint32_t armor;
};

struct CombatDamageResult {
    uint32_t attack_roll;
    uint32_t defense_roll;
    uint32_t armor_roll;
    uint32_t damage;
    uint8_t block_type;
};

struct CombatSkillState {
    uint16_t level;
    uint64_t tries;
};

struct CombatLevelState {
    uint32_t level;
    uint64_t experience;
};

/* Stance adjustment is applied before the triangular roll. */
uint32_t combat_adjust_attack(uint32_t attack, CombatFightMode mode);
uint32_t combat_adjust_defense(uint32_t defense, CombatFightMode mode);

/*
 * Classic triangular roll:
 *   floor((5 * skill + 50) * value * floor((r1 + r2) / 2) / 10000)
 * Random inputs are normalized to 0..99, so arbitrary PRNG words are safe.
 */
uint32_t combat_triangular_roll(uint32_t skill, uint32_t value,
                                uint32_t random_a, uint32_t random_b);
uint32_t combat_attack_roll(uint32_t skill, uint32_t weapon_attack,
                            CombatFightMode mode,
                            uint32_t random_a, uint32_t random_b);
uint32_t combat_defense_roll(uint32_t skill, uint32_t defense,
                             CombatFightMode mode,
                             uint32_t random_a, uint32_t random_b);

/* floor(armor / 2) + random % floor(armor / 2); armor 1 always absorbs 1. */
uint32_t combat_armor_reduction(uint32_t armor, uint32_t random_value);

/* Resolve defense, then armor, then the classic 50% PvP reduction. */
CombatDamageResult combat_resolve_melee(
    uint32_t attack_skill, uint32_t weapon_attack,
    CombatFightMode attacker_mode,
    uint32_t defense_skill, uint32_t defense_value,
    CombatFightMode defender_mode,
    uint32_t armor, int is_player_vs_player,
    const CombatRandomRolls& random);

/* Cumulative experience required to have reached level. */
uint64_t combat_experience_for_level(uint32_t level);
uint32_t combat_level_for_experience(uint64_t experience);
uint8_t combat_level_percent(uint32_t level, uint64_t experience);

/* Adds experience with saturation and recomputes level. Returns levels won. */
uint32_t combat_add_experience(CombatLevelState* state, uint64_t amount);

/* Carry capacity in hundredths of an ounce, saturated to uint32_t.
 * Vocations 1..4 are knight, paladin, sorcerer, druid; 5..8 are their
 * promotions. They reach 470 oz at level 8, then gain 25/20/10/10 oz per
 * level. Vocationless and unknown vocations retain the map's source curve.
 * Level zero is treated as level one. */
uint32_t combat_capacity_hundredths(uint32_t level, uint8_t vocation,
                                    uint32_t source_base_ounces,
                                    uint32_t source_per_level_ounces);

/*
 * Required tries to advance from current_level to current_level + 1.
 * The vocationless curve uses the long-standing public-emulator starter
 * bases (50/50/50/50/30/100/20) and integer multipliers (1.5 for melee and
 * shielding, 2.0 for distance, 1.1 for fishing).  Each step floors, making
 * the curve stable across compilers rather than dependent on floating-point
 * pow() rounding.
 */
uint64_t combat_skill_required_tries(CombatSkill skill,
                                      uint16_t current_level);
uint8_t combat_skill_percent(CombatSkill skill,
                             uint16_t current_level, uint64_t tries);

/* Adds tries, carrying across as many skill levels as necessary. */
uint16_t combat_add_skill_tries(CombatSkill skill, CombatSkillState* state,
                                uint64_t amount);

/* Exact classic death loss: subtract floor(total * percent / 100). */
uint64_t combat_decrease_percent(uint64_t total, uint8_t percent);

/* Convert the compact current-level/progress representation to and from the
 * cumulative skill experience on which the original death loss operates. */
uint64_t combat_skill_total_tries(CombatSkill skill,
                                  const CombatSkillState* state);
void combat_skill_from_total_tries(CombatSkill skill, uint64_t total,
                                   CombatSkillState* state);

/* Apply one percentage loss to level experience and every supplied skill.
 * The caller owns the arrays so this remains allocation-free and usable by
 * both the desktop server and the eventual ESP32 build. */
void combat_apply_death_penalty(CombatLevelState* level,
                                CombatSkillState* skills,
                                uint8_t skill_count,
                                uint8_t percent);

#endif /* TIBIAESP_COMBAT_MODEL_H */
