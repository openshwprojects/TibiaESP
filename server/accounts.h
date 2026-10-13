/*
 * accounts.h - tiny immutable account/character table for local testing.
 */
#ifndef TIBIAESP_ACCOUNTS_H
#define TIBIAESP_ACCOUNTS_H

#include <stdint.h>

#define ACCOUNT_COUNT 4

struct AccountRecord {
    uint8_t player_index;
    uint32_t number;
    const char* character;
    uint32_t creature_id;
    uint8_t look_head;
    uint8_t look_body;
    uint8_t look_legs;
    uint8_t look_feet;
};

const AccountRecord* account_by_number(uint32_t number);
const AccountRecord* account_by_index(uint8_t index);
const AccountRecord* account_by_name(const char* character);
const AccountRecord* account_authenticate(uint32_t number,
                                          const char* password);
const AccountRecord* account_authenticate_character(uint32_t number,
                                                    const char* password,
                                                    const char* character);

#endif /* TIBIAESP_ACCOUNTS_H */
