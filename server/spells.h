/*
 * spells.h - immutable starter spell definitions.
 */
#ifndef TIBIAESP_SPELLS_H
#define TIBIAESP_SPELLS_H

#include <stdint.h>

enum SpellKind {
    SPELL_LIGHT,
    SPELL_HEAL,
    SPELL_DIRECTION_EFFECT
};

struct SpellDefinition {
    const char* words;
    uint16_t mana_cost;
    uint8_t kind;
    uint8_t power;
    uint8_t effect;
    uint8_t light_level;
    uint8_t light_color;
    uint32_t duration_ms;
};

const SpellDefinition* spell_find(const char* words);

#endif /* TIBIAESP_SPELLS_H */
