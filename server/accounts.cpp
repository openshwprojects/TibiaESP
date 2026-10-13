/*
 * accounts.cpp - see accounts.h
 */
#include "accounts.h"

#include <stdio.h>
#include <string.h>

static const AccountRecord g_accounts[ACCOUNT_COUNT] = {
    {0, 1234u, "Test",  0x10000001u, 78, 69, 58, 76},
    {1, 1235u, "Test2", 0x10000002u, 95, 86, 77, 76},
    {2, 1236u, "Test3", 0x10000003u, 68, 94, 86, 76},
    {3, 1237u, "Test4", 0x10000004u, 79, 88, 69, 76}
};

const AccountRecord* account_by_number(uint32_t number)
{
    for (int i = 0; i < ACCOUNT_COUNT; ++i) {
        if (g_accounts[i].number == number) {
            return &g_accounts[i];
        }
    }
    return 0;
}

const AccountRecord* account_by_index(uint8_t index)
{
    if (index < ACCOUNT_COUNT) {
        return &g_accounts[index];
    }
    return 0;
}

#ifdef _WIN32
#define strcasecmp _stricmp
#endif

const AccountRecord* account_by_name(const char* character)
{
    if (!character || !character[0]) {
        return 0;
    }
    for (int i = 0; i < ACCOUNT_COUNT; ++i) {
        if (strcasecmp(g_accounts[i].character, character) == 0) {
            return &g_accounts[i];
        }
    }
    return 0;
}

const AccountRecord* account_authenticate(uint32_t number,
                                          const char* password)
{
    const AccountRecord* account = account_by_number(number);
    if (!account || !password) {
        return 0;
    }

    char expected[16];
    snprintf(expected, sizeof(expected), "%u", (unsigned)number);
    return strcmp(password, expected) == 0 ? account : 0;
}

const AccountRecord* account_authenticate_character(uint32_t number,
                                                    const char* password,
                                                    const char* character)
{
    const AccountRecord* account = account_authenticate(number, password);
    if (!account || !character || strcmp(account->character, character) != 0) {
        return 0;
    }
    return account;
}
