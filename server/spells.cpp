/*
 * spells.cpp - see spells.h
 */
#include "spells.h"

static const SpellDefinition g_spells[] = {
    /* words, mana, kind, power, effect, light_level, light_color, duration_ms, min_level, rune_item_id, charges */
    {"utevo lux",            20, SPELL_LIGHT,            0, 12, 6, 215, 370000u,  1,    0, 0},
    {"utevo gran lux",       60, SPELL_LIGHT,            0, 12, 8, 215, 695000u,  1,    0, 0},
    {"exura",                25, SPELL_HEAL,            30, 12, 0,   0,      0u,  1,    0, 0},
    {"exura gran",           40, SPELL_HEAL,            60, 12, 0,   0,      0u,  1,    0, 0},
    {"exura vita",          160, SPELL_HEAL,           250, 12, 0,   0,      0u, 20,    0, 0},
    {"exana pox",            30, SPELL_ANTIDOTE,         0, 12, 0,   0,      0u, 10,    0, 0},
    {"exori vis",            20, SPELL_DIRECTION_EFFECT, 0, 12, 0,   0,      0u,  1,    0, 0},
    {"utana vid",           440, SPELL_INVISIBILITY,     0, 12, 0,   0, 200000u, 35,    0, 0},
    {"utamo vita",           50, SPELL_MAGIC_SHIELD,     0, 12, 0,   0, 200000u, 14,    0, 0},
    {"utani hur",            60, SPELL_HASTE,           30, 12, 0,   0,  33000u, 14,    0, 0},
    {"utani gran hur",      100, SPELL_HASTE,           70, 12, 0,   0,  22000u, 20,    0, 0},

    /* Rune conjurations (all 27 classic runes) */
    {"adana mort",          600, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 27, 3203, 1}, /* Animate Dead */
    {"adana pox",           200, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 15, 3153, 1}, /* Antidote Rune */
    {"adevo ina",           600, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 27, 3178, 1}, /* Chameleon */
    {"adeta sio",           200, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 16, 3177, 1}, /* Convince Creature */
    {"adito tera",          200, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 21, 3197, 3}, /* Desintegrate */
    {"adito grav",          120, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 17, 3148, 3}, /* Destroy Field */
    {"adevo mas vis",       880, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 37, 3149, 2}, /* Energy Bomb */
    {"adevo grav vis",      320, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 18, 3164, 3}, /* Energy Field */
    {"adevo mas grav vis", 1000, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 41, 3166, 4}, /* Energy Wall */
    {"adevo res pox",       400, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 21, 3179, 3}, /* Envenom */
    {"adevo mas hur",       720, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 31, 3200, 3}, /* Explosion */
    {"adori flam",          160, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 17, 3189, 2}, /* Fireball */
    {"adevo mas flam",      600, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 27, 3192, 2}, /* Firebomb */
    {"adevo grav flam",     240, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 15, 3188, 3}, /* Fire Field */
    {"adevo mas grav flam", 780, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 33, 3190, 4}, /* Fire Wall */
    {"adori gran flam",     480, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 23, 3191, 2}, /* Great Fireball */
    {"adori gran",          280, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 25, 3198, 5}, /* Heavy Magic Missile */
    {"adura gran",          240, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 15, 3152, 1}, /* Intense Healing Rune */
    {"adori",               120, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 15, 3174, 5}, /* Light Magic Missile */
    {"adevo grav tera",     750, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 32, 3180, 3}, /* Magic Wall */
    {"adana ani",          1400, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 54, 3165, 1}, /* Paralyze */
    {"adevo mas pox",       520, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 25, 3173, 2}, /* Poison Bomb */
    {"adevo grav pox",      200, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 14, 3172, 3}, /* Poison Field */
    {"adevo mas grav pox",  640, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 29, 3176, 4}, /* Poison Wall */
    {"adevo res flam",      600, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 27, 3195, 2}, /* Soulfire */
    {"adori vita vis",      880, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 45, 3155, 1}, /* Sudden Death */
    {"adura vita",          400, SPELL_RUNE_CONJURE,     0, 12, 0,   0,      0u, 24, 3160, 1}  /* Ultimate Healing Rune */
};

static char ascii_fold(char value)
{
    return value >= 'A' && value <= 'Z'
        ? (char)(value - 'A' + 'a') : value;
}

/* The original spell parser trims and collapses whitespace before matching.
 * Do the comparison without allocating a second command buffer. */
static int spell_words_equal(const char* input, const char* canonical)
{
    while (*input == ' ') {
        ++input;
    }
    while (*canonical) {
        if (*canonical == ' ') {
            if (*input != ' ') {
                return 0;
            }
            while (*input == ' ') {
                ++input;
            }
            ++canonical;
        } else if (ascii_fold(*input++) != *canonical++) {
            return 0;
        }
    }
    while (*input == ' ') {
        ++input;
    }
    return *input == 0;
}

const SpellDefinition* spell_find(const char* words)
{
    if (!words) {
        return 0;
    }
    for (unsigned i = 0; i < sizeof(g_spells) / sizeof(g_spells[0]); ++i) {
        if (spell_words_equal(words, g_spells[i].words)) {
            return &g_spells[i];
        }
    }
    return 0;
}
