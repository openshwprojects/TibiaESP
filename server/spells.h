/*
 * spells.h - immutable starter spell definitions.
 */
#ifndef TIBIAESP_SPELLS_H
#define TIBIAESP_SPELLS_H

#include <stdint.h>

enum SpellKind {
    SPELL_LIGHT,
    SPELL_HEAL,
    SPELL_DIRECTION_EFFECT,
    SPELL_RUNE_CONJURE,
    SPELL_INVISIBILITY,
    SPELL_MAGIC_SHIELD,
    SPELL_ANTIDOTE,
    SPELL_HASTE,
    SPELL_CONJURE_ITEM,
    SPELL_AOE_ATTACK,
    SPELL_MASS_HEAL,
    SPELL_CHALLENGE,
    SPELL_CANCEL_INVIS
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
    uint16_t min_level;
    uint16_t rune_item_id;
    uint8_t  charges;
};

const SpellDefinition* spell_find(const char* words);

#endif /* TIBIAESP_SPELLS_H */
