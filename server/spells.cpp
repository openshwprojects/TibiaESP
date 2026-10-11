/*
 * spells.cpp - see spells.h
 */
#include "spells.h"

static const SpellDefinition g_spells[] = {
    /* words, mana, kind, power/effect, light, duration */
    {"utevo lux",      20, SPELL_LIGHT,            0, 12, 6, 215, 370000u},
    {"utevo gran lux", 60, SPELL_LIGHT,            0, 12, 8, 215, 695000u},
    {"exura",          25, SPELL_HEAL,            30, 12, 0,   0,      0u},
    {"exura gran",     40, SPELL_HEAL,            60, 12, 0,   0,      0u},
    {"exori vis",      20, SPELL_DIRECTION_EFFECT, 0, 12, 0,   0,      0u}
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
