/*
 * combat_model.cpp - see combat_model.h
 */
#include "combat_model.h"

static uint64_t u64_max_value()
{
    return ~(uint64_t)0;
}

static uint64_t add_saturated(uint64_t a, uint64_t b)
{
    const uint64_t maximum = u64_max_value();
    return b > maximum - a ? maximum : a + b;
}

static uint64_t multiply_saturated(uint64_t a, uint64_t b)
{
    if (a == 0 || b == 0) {
        return 0;
    }
    if ((a | b) <= (uint64_t)0xFFFFFFFFu) {
        return a * b;
    }
    const uint64_t maximum = u64_max_value();
    return a > maximum / b ? maximum : a * b;
}

/* Exact floor(value * numerator / denominator), without a wide temporary. */
static uint64_t multiply_divide_saturated(uint64_t value,
                                           uint32_t numerator,
                                           uint32_t denominator)
{
    if (denominator == 0) {
        return u64_max_value();
    }
    const uint64_t quotient = value / denominator;
    const uint64_t remainder = value % denominator;
    const uint64_t whole = multiply_saturated(quotient, numerator);
    const uint64_t fraction = (remainder * numerator) / denominator;
    return add_saturated(whole, fraction);
}

static uint32_t to_u32_saturated(uint64_t value)
{
    const uint32_t maximum = ~(uint32_t)0;
    return value > (uint64_t)maximum ? maximum : (uint32_t)value;
}

static CombatFightMode valid_mode(CombatFightMode mode)
{
    if (mode == COMBAT_FIGHT_ATTACK || mode == COMBAT_FIGHT_DEFENSIVE) {
        return mode;
    }
    return COMBAT_FIGHT_BALANCED;
}

static uint32_t apply_percent(uint32_t value, uint32_t percent)
{
    return to_u32_saturated(((uint64_t)value * percent) / 100u);
}

uint32_t combat_adjust_attack(uint32_t attack, CombatFightMode mode)
{
    switch (valid_mode(mode)) {
    case COMBAT_FIGHT_ATTACK:
        return apply_percent(attack, 120u);
    case COMBAT_FIGHT_DEFENSIVE:
        return apply_percent(attack, 60u);
    default:
        return attack;
    }
}

uint32_t combat_adjust_defense(uint32_t defense, CombatFightMode mode)
{
    switch (valid_mode(mode)) {
    case COMBAT_FIGHT_ATTACK:
        return apply_percent(defense, 60u);
    case COMBAT_FIGHT_DEFENSIVE:
        return apply_percent(defense, 180u);
    default:
        return defense;
    }
}

uint32_t combat_triangular_roll(uint32_t skill, uint32_t value,
                                uint32_t random_a, uint32_t random_b)
{
    const uint32_t average = ((random_a % 100u) +
                              (random_b % 100u)) / 2u;
    if (skill <= 10000u && value <= 10000u) {
        const uint64_t skill_term = (uint64_t)5u * (uint64_t)skill + 50u;
        return (uint32_t)((skill_term * (uint64_t)value * (uint64_t)average) / 10000u);
    }
    const uint64_t skill_term = add_saturated(
        multiply_saturated(5u, (uint64_t)skill), 50u);
    const uint64_t base = multiply_saturated(skill_term, (uint64_t)value);
    const uint64_t rolled = multiply_saturated(base, average);
    return to_u32_saturated(rolled / 10000u);
}

uint32_t combat_attack_roll(uint32_t skill, uint32_t weapon_attack,
                            CombatFightMode mode,
                            uint32_t random_a, uint32_t random_b)
{
    return combat_triangular_roll(skill,
                                  combat_adjust_attack(weapon_attack, mode),
                                  random_a, random_b);
}

uint32_t combat_defense_roll(uint32_t skill, uint32_t defense,
                             CombatFightMode mode,
                             uint32_t random_a, uint32_t random_b)
{
    return combat_triangular_roll(skill,
                                  combat_adjust_defense(defense, mode),
                                  random_a, random_b);
}

uint32_t combat_armor_reduction(uint32_t armor, uint32_t random_value)
{
    if (armor == 0) {
        return 0;
    }
    if (armor == 1) {
        return 1;
    }
    const uint32_t half = armor / 2u;
    return half + random_value % half;
}

CombatDamageResult combat_resolve_melee(
    uint32_t attack_skill, uint32_t weapon_attack,
    CombatFightMode attacker_mode,
    uint32_t defense_skill, uint32_t defense_value,
    CombatFightMode defender_mode,
    uint32_t armor, int is_player_vs_player,
    const CombatRandomRolls& random)
{
    CombatDamageResult result;
    result.attack_roll = combat_attack_roll(attack_skill, weapon_attack,
                                             attacker_mode,
                                             random.attack_a,
                                             random.attack_b);
    result.defense_roll = combat_defense_roll(defense_skill, defense_value,
                                               defender_mode,
                                               random.defense_a,
                                               random.defense_b);
    result.armor_roll = 0;
    result.damage = 0;
    result.block_type = COMBAT_BLOCK_NONE;

    if (result.attack_roll <= result.defense_roll) {
        result.block_type = COMBAT_BLOCK_DEFENSE;
        return result;
    }

    uint32_t remaining = result.attack_roll - result.defense_roll;
    result.armor_roll = combat_armor_reduction(armor, random.armor);
    if (result.armor_roll >= remaining) {
        result.block_type = COMBAT_BLOCK_ARMOR;
        return result;
    }

    remaining -= result.armor_roll;
    if (is_player_vs_player) {
        remaining /= 2u;
    }
    result.damage = remaining;
    return result;
}

uint32_t combat_capacity_hundredths(uint32_t level, uint8_t vocation,
                                    uint32_t source_base_ounces,
                                    uint32_t source_per_level_ounces)
{
    if (level == 0u) level = 1u;
    uint64_t capacity;
    if (vocation >= 1u && vocation <= 8u) {
        if (level <= 8u) {
            capacity = 400u + (level - 1u) * 10u;
        } else {
            const uint8_t base_vocation = (uint8_t)((vocation - 1u) % 4u);
            const uint32_t gain = base_vocation == 0u ? 25u :
                                  (base_vocation == 1u ? 20u : 10u);
            capacity = 470u + (uint64_t)(level - 8u) * gain;
        }
    } else {
        capacity = source_base_ounces +
            (uint64_t)(level - 1u) * source_per_level_ounces;
    }
    return to_u32_saturated(multiply_saturated(capacity, 100u));
}

static uint64_t g_exp_lut[256];
static int g_exp_lut_ready = 0;

static uint64_t combat_experience_for_level_calc(uint32_t level)
{
    if (level <= 1u) {
        return 0;
    }

    /*
     * 50 * n * (n*n - 3*n + 8) / 3, n = level - 1.
     * One of the two factors is always divisible by three; divide first to
     * retain the exact integer result and make overflow checks meaningful.
     */
    uint64_t n = (uint64_t)level - 1u;
    const uint64_t square = n * n; /* uint32 squared always fits uint64_t. */
    uint64_t polynomial = square - 3u * n + 8u;
    if (n % 3u == 0u) {
        n /= 3u;
    } else {
        polynomial /= 3u;
    }
    return multiply_saturated(multiply_saturated(n, polynomial), 50u);
}

static void combat_ensure_exp_lut(void)
{
    if (!g_exp_lut_ready) {
        for (uint32_t lv = 0u; lv < 256u; ++lv) {
            g_exp_lut[lv] = combat_experience_for_level_calc(lv);
        }
        g_exp_lut_ready = 1;
    }
}

uint64_t combat_experience_for_level(uint32_t level)
{
    if (level < 256u) {
        combat_ensure_exp_lut();
        return g_exp_lut[level];
    }
    return combat_experience_for_level_calc(level);
}

uint32_t combat_level_for_experience(uint64_t experience)
{
    combat_ensure_exp_lut();
    if (experience < g_exp_lut[255]) {
        uint32_t low = 1u;
        uint32_t high = 254u;
        while (low < high) {
            const uint32_t middle = (low + high + 1u) >> 1;
            if (g_exp_lut[middle] <= experience) {
                low = middle;
            } else {
                high = middle - 1u;
            }
        }
        return low;
    }
    /* Binary search avoids a level-by-level loop for imported characters. */
    uint32_t low = 255u;
    uint32_t high = ~(uint32_t)0;
    while (low < high) {
        const uint32_t middle = low + (high - low) / 2u + 1u;
        const uint64_t needed = combat_experience_for_level_calc(middle);
        if (needed != u64_max_value() && needed <= experience) {
            low = middle;
        } else {
            high = middle - 1u;
        }
    }
    return low;
}

/* floor(value * 100 / range), without overflowing value * 100. */
static uint8_t percent_of(uint64_t value, uint64_t range)
{
    if (range == 0 || value >= range) {
        return value >= range && range != 0 ? 100u : 0u;
    }
    if (value <= u64_max_value() / 100u) {
        return (uint8_t)((value * 100u) / range);
    }

    const uint64_t hundreds = range / 100u;
    const uint64_t remainder = range % 100u;
    for (uint32_t percent = 99u; percent > 0u; --percent) {
        const uint64_t threshold = hundreds * percent +
            (remainder * percent + 99u) / 100u;
        if (value >= threshold) {
            return (uint8_t)percent;
        }
    }
    return 0;
}

uint8_t combat_level_percent(uint32_t level, uint64_t experience)
{
    const uint64_t current = combat_experience_for_level(level);
    const uint64_t next = combat_experience_for_level(level +
        (level != ~(uint32_t)0 ? 1u : 0u));
    if (experience <= current || next <= current || next == u64_max_value()) {
        return 0;
    }
    return percent_of(experience - current, next - current);
}

uint32_t combat_add_experience(CombatLevelState* state, uint64_t amount)
{
    if (!state) {
        return 0;
    }
    const uint32_t old_level = state->level ? state->level : 1u;
    state->experience = add_saturated(state->experience, amount);
    if (old_level < 255u) {
        combat_ensure_exp_lut();
        if (state->experience >= g_exp_lut[old_level] &&
            state->experience < g_exp_lut[old_level + 1u]) {
            state->level = old_level;
            return 0u;
        }
    }
    state->level = combat_level_for_experience(state->experience);
    return state->level > old_level ? state->level - old_level : 0u;
}

static int valid_skill(CombatSkill skill)
{
    return skill >= COMBAT_SKILL_FIST && skill < COMBAT_SKILL_COUNT;
}

static uint64_t g_skill_req_lut[COMBAT_SKILL_COUNT][128];
static int g_skill_req_lut_ready = 0;

static void combat_ensure_skill_lut(void)
{
    if (g_skill_req_lut_ready) {
        return;
    }
    static const uint32_t bases[COMBAT_SKILL_COUNT] = {
        50u, 50u, 50u, 50u, 30u, 100u, 20u
    };
    static const uint32_t numerators[COMBAT_SKILL_COUNT] = {
        3u, 3u, 3u, 3u, 2u, 3u, 11u
    };
    static const uint32_t denominators[COMBAT_SKILL_COUNT] = {
        2u, 2u, 2u, 2u, 1u, 2u, 10u
    };
    for (unsigned s = 0; s < COMBAT_SKILL_COUNT; ++s) {
        uint64_t req = bases[s];
        for (unsigned lv = 0; lv <= 10u; ++lv) {
            g_skill_req_lut[s][lv] = req;
        }
        for (unsigned lv = 11u; lv < 128u; ++lv) {
            if (req != u64_max_value()) {
                req = multiply_divide_saturated(req, numerators[s], denominators[s]);
            }
            g_skill_req_lut[s][lv] = req;
        }
    }
    g_skill_req_lut_ready = 1;
}

uint64_t combat_skill_required_tries(CombatSkill skill,
                                      uint16_t current_level)
{
    if (!valid_skill(skill)) {
        return 0;
    }
    combat_ensure_skill_lut();
    if (current_level < 128u) {
        return g_skill_req_lut[(unsigned)skill][current_level];
    }
    static const uint32_t numerators[COMBAT_SKILL_COUNT] = {
        3u, 3u, 3u, 3u, 2u, 3u, 11u
    };
    static const uint32_t denominators[COMBAT_SKILL_COUNT] = {
        2u, 2u, 2u, 2u, 1u, 2u, 10u
    };
    uint64_t required = g_skill_req_lut[(unsigned)skill][127u];
    const uint16_t steps = (uint16_t)(current_level - 127u);
    for (uint16_t i = 0; i < steps; ++i) {
        required = multiply_divide_saturated(
            required, numerators[(unsigned)skill],
            denominators[(unsigned)skill]);
        if (required == u64_max_value()) {
            return required;
        }
    }
    return required;
}

uint8_t combat_skill_percent(CombatSkill skill,
                             uint16_t current_level, uint64_t tries)
{
    const uint64_t required = combat_skill_required_tries(skill,
                                                           current_level);
    return required ? percent_of(tries, required) : 0u;
}

uint16_t combat_add_skill_tries(CombatSkill skill, CombatSkillState* state,
                                uint64_t amount)
{
    if (!state || !valid_skill(skill)) {
        return 0;
    }
    if (state->level < 10u) {
        state->level = 10u;
    }
    state->tries = add_saturated(state->tries, amount);

    uint16_t gained = 0;
    while (state->level != ~(uint16_t)0) {
        const uint64_t required = combat_skill_required_tries(skill,
                                                               state->level);
        if (required == 0 || required == u64_max_value() ||
            state->tries < required) {
            break;
        }
        state->tries -= required;
        ++state->level;
        ++gained;
    }
    return gained;
}

uint64_t combat_decrease_percent(uint64_t total, uint8_t percent)
{
    uint32_t bounded = percent > 100u ? 100u : percent;
    uint64_t loss = multiply_divide_saturated(total, bounded, 100u);
    return loss < total ? total - loss : 0;
}

uint64_t combat_skill_total_tries(CombatSkill skill,
                                  const CombatSkillState* state)
{
    if (!state || !valid_skill(skill)) {
        return 0;
    }
    uint16_t level = state->level > 10u ? state->level : 10u;
    uint64_t total = 0;
    for (uint16_t current = 10u; current < level; ++current) {
        uint64_t required = combat_skill_required_tries(skill, current);
        total = add_saturated(total, required);
    }
    return add_saturated(total, state->tries);
}

void combat_skill_from_total_tries(CombatSkill skill, uint64_t total,
                                   CombatSkillState* state)
{
    if (!state || !valid_skill(skill)) {
        return;
    }
    state->level = 10u;
    while (state->level != ~(uint16_t)0) {
        uint64_t required = combat_skill_required_tries(skill, state->level);
        if (required == 0 || required == u64_max_value() || total < required) {
            break;
        }
        total -= required;
        ++state->level;
    }
    state->tries = total;
}

void combat_apply_death_penalty(CombatLevelState* level,
                                CombatSkillState* skills,
                                uint8_t skill_count,
                                uint8_t percent)
{
    if (level) {
        level->experience = combat_decrease_percent(level->experience, percent);
        level->level = combat_level_for_experience(level->experience);
    }
    if (!skills) {
        return;
    }
    uint8_t count = skill_count < COMBAT_SKILL_COUNT
        ? skill_count : (uint8_t)COMBAT_SKILL_COUNT;
    for (uint8_t i = 0; i < count; ++i) {
        CombatSkillState* state = &skills[i];
        uint64_t total = combat_skill_total_tries((CombatSkill)i, state);
        total = combat_decrease_percent(total, percent);
        combat_skill_from_total_tries((CombatSkill)i, total, state);
    }
}
