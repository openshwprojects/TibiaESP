/*
 * accounts.cpp - see accounts.h
 */
#include "accounts.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define strcasecmp _stricmp
#endif

static char g_accounts_path[512] = {0};
static char g_char_names[ACCOUNT_COUNT][32];
static char g_passwords[ACCOUNT_COUNT][32];
static uint8_t g_account_active[ACCOUNT_COUNT];
static AccountRecord g_accounts[ACCOUNT_COUNT];
static int g_defaults_ready = 0;

static void ensure_defaults(void)
{
    if (g_defaults_ready) {
        return;
    }
    memset(g_char_names, 0, sizeof(g_char_names));
    memset(g_passwords, 0, sizeof(g_passwords));
    memset(g_account_active, 0, sizeof(g_account_active));
    memset(g_accounts, 0, sizeof(g_accounts));

    static const struct {
        uint32_t number;
        const char* name;
        const char* pass;
        uint8_t head, body, legs, feet;
    } kDefaults[DEFAULT_ACCOUNT_COUNT] = {
        {1234u, "Test",  "1234", 78, 69, 58, 76},
        {1235u, "Test2", "1235", 95, 86, 77, 76},
        {1236u, "Test3", "1236", 68, 94, 86, 76},
        {1237u, "Test4", "1237", 79, 88, 69, 76}
    };

    for (int i = 0; i < DEFAULT_ACCOUNT_COUNT; ++i) {
        snprintf(g_char_names[i], sizeof(g_char_names[i]), "%s", kDefaults[i].name);
        snprintf(g_passwords[i], sizeof(g_passwords[i]), "%s", kDefaults[i].pass);
        g_account_active[i] = 1;
        g_accounts[i].player_index = (uint8_t)i;
        g_accounts[i].number = kDefaults[i].number;
        g_accounts[i].character = g_char_names[i];
        g_accounts[i].creature_id = 0x10000001u + (uint32_t)i;
        g_accounts[i].look_head = kDefaults[i].head;
        g_accounts[i].look_body = kDefaults[i].body;
        g_accounts[i].look_legs = kDefaults[i].legs;
        g_accounts[i].look_feet = kDefaults[i].feet;
    }
    g_defaults_ready = 1;
}

static void save_accounts_file(void)
{
    if (!g_accounts_path[0]) {
        return;
    }
    static char buf[4096];
    size_t pos = 0;
    for (int i = DEFAULT_ACCOUNT_COUNT; i < ACCOUNT_COUNT; ++i) {
        if (!g_account_active[i]) {
            continue;
        }
        int n = snprintf(buf + pos, sizeof(buf) - pos, "%d|%u|%s|%s\n",
                         i,
                         (unsigned)g_accounts[i].number,
                         g_passwords[i],
                         g_char_names[i]);
        if (n > 0 && pos + (size_t)n < sizeof(buf)) {
            pos += (size_t)n;
        }
    }
    FILE* f = fopen(g_accounts_path, "wb");
    if (!f) {
        return;
    }
    if (pos > 0) {
        fwrite(buf, 1, pos, f);
    }
    fclose(f);
}

void accounts_init(const char* map_root)
{
    g_defaults_ready = 0;
    ensure_defaults();
    g_accounts_path[0] = '\0';
    if (!map_root || !map_root[0]) {
        return;
    }
    snprintf(g_accounts_path, sizeof(g_accounts_path), "%s/accounts.dat", map_root);

    FILE* f = fopen(g_accounts_path, "rb");
    if (!f) {
        return;
    }
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) {
            line[--len] = '\0';
        }
        if (!line[0] || line[0] == '#') {
            continue;
        }
        char* p1 = strchr(line, '|');
        if (!p1) continue;
        *p1++ = '\0';
        char* p2 = strchr(p1, '|');
        if (!p2) continue;
        *p2++ = '\0';
        char* p3 = strchr(p2, '|');
        if (!p3) continue;
        *p3++ = '\0';

        int idx = atoi(line);
        uint32_t acc_num = (uint32_t)strtoul(p1, 0, 10);
        const char* pass = p2;
        const char* cname = p3;
        if (idx < DEFAULT_ACCOUNT_COUNT || idx >= ACCOUNT_COUNT ||
            acc_num == 0 || !pass[0] || !cname[0]) {
            continue;
        }
        snprintf(g_char_names[idx], sizeof(g_char_names[idx]), "%s", cname);
        snprintf(g_passwords[idx], sizeof(g_passwords[idx]), "%s", pass);
        g_account_active[idx] = 1;
        g_accounts[idx].player_index = (uint8_t)idx;
        g_accounts[idx].number = acc_num;
        g_accounts[idx].character = g_char_names[idx];
        g_accounts[idx].creature_id = 0x10000001u + (uint32_t)idx;
        g_accounts[idx].look_head = (uint8_t)(60 + (idx * 7) % 50);
        g_accounts[idx].look_body = (uint8_t)(65 + (idx * 11) % 50);
        g_accounts[idx].look_legs = (uint8_t)(55 + (idx * 13) % 50);
        g_accounts[idx].look_feet = 76;
    }
    fclose(f);
}

int accounts_active_count(void)
{
    ensure_defaults();
    int count = 0;
    for (int i = 0; i < ACCOUNT_COUNT; ++i) {
        if (g_account_active[i]) {
            ++count;
        }
    }
    return count;
}

const AccountRecord* account_by_number(uint32_t number)
{
    ensure_defaults();
    for (int i = 0; i < ACCOUNT_COUNT; ++i) {
        if (g_account_active[i] && g_accounts[i].number == number) {
            return &g_accounts[i];
        }
    }
    return 0;
}

int account_list_by_number(uint32_t number,
                           const AccountRecord** out_records,
                           int max_out)
{
    ensure_defaults();
    if (!out_records || max_out <= 0) {
        return 0;
    }
    int count = 0;
    for (int i = 0; i < ACCOUNT_COUNT && count < max_out; ++i) {
        if (g_account_active[i] && g_accounts[i].number == number) {
            out_records[count++] = &g_accounts[i];
        }
    }
    return count;
}

const AccountRecord* account_by_index(uint8_t index)
{
    ensure_defaults();
    if (index < ACCOUNT_COUNT && g_account_active[index]) {
        return &g_accounts[index];
    }
    return 0;
}

const AccountRecord* account_by_name(const char* character)
{
    ensure_defaults();
    if (!character || !character[0]) {
        return 0;
    }
    for (int i = 0; i < ACCOUNT_COUNT; ++i) {
        if (g_account_active[i] && strcasecmp(g_accounts[i].character, character) == 0) {
            return &g_accounts[i];
        }
    }
    return 0;
}

const AccountRecord* account_authenticate(uint32_t number,
                                          const char* password)
{
    ensure_defaults();
    if (!password) {
        return 0;
    }
    for (int i = 0; i < ACCOUNT_COUNT; ++i) {
        if (g_account_active[i] && g_accounts[i].number == number) {
            return strcmp(password, g_passwords[i]) == 0 ? &g_accounts[i] : 0;
        }
    }
    return 0;
}

const AccountRecord* account_authenticate_character(uint32_t number,
                                                    const char* password,
                                                    const char* character)
{
    ensure_defaults();
    if (!password || !character || !character[0]) {
        return 0;
    }
    for (int i = 0; i < ACCOUNT_COUNT; ++i) {
        if (g_account_active[i] &&
            g_accounts[i].number == number &&
            strcasecmp(g_accounts[i].character, character) == 0 &&
            strcmp(password, g_passwords[i]) == 0) {
            return &g_accounts[i];
        }
    }
    return 0;
}

const AccountRecord* account_create(uint32_t number,
                                    const char* password,
                                    const char* character,
                                    char* err_buf,
                                    int err_cap)
{
    ensure_defaults();
    if (err_buf && err_cap > 0) {
        err_buf[0] = '\0';
    }
    if (number == 0) {
        if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Account number must be greater than 0.");
        return 0;
    }
    if (!password || !password[0] || strlen(password) > 28) {
        if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Password must be 1 to 28 characters.");
        return 0;
    }
    for (const char* p = password; *p; ++p) {
        if ((unsigned char)*p < 32 || *p == '|') {
            if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Password contains invalid characters.");
            return 0;
        }
    }
    if (!character) {
        if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Character name is required.");
        return 0;
    }

    char clean_name[32];
    int clen = 0;
    while (*character == ' ' || *character == '\t') ++character;
    for (const char* p = character; *p && clen < 24; ++p) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c) || c == ' ' || c == '-' || c == '\'') {
            clean_name[clen++] = (char)c;
        } else {
            if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Character name may only contain letters, numbers, spaces, hyphens, or apostrophes.");
            return 0;
        }
    }
    while (clen > 0 && clean_name[clen - 1] == ' ') --clen;
    clean_name[clen] = '\0';
    if (clen < 2) {
        if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Character name must be 2 to 24 characters.");
        return 0;
    }

    const AccountRecord* by_num = account_by_number(number);
    const AccountRecord* by_name = account_by_name(clean_name);

    /* Allow updating password on an existing custom account if character belongs to this account */
    if (by_name && by_name->number == number && by_name->player_index >= DEFAULT_ACCOUNT_COUNT) {
        for (int i = DEFAULT_ACCOUNT_COUNT; i < ACCOUNT_COUNT; ++i) {
            if (g_account_active[i] && g_accounts[i].number == number) {
                snprintf(g_passwords[i], sizeof(g_passwords[i]), "%s", password);
            }
        }
        uint8_t idx = by_name->player_index;
        snprintf(g_char_names[idx], sizeof(g_char_names[idx]), "%s", clean_name);
        save_accounts_file();
        return &g_accounts[idx];
    }
    if (by_name) {
        if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Character name '%s' is already taken.", clean_name);
        return 0;
    }
    /* If account number already exists, allow adding another character to it if the password matches */
    if (by_num) {
        if (strcmp(password, g_passwords[by_num->player_index]) != 0) {
            if (err_buf && err_cap > 0) {
                snprintf(err_buf, (size_t)err_cap,
                         "Account %u already exists. Enter its existing password to add another character to it.",
                         (unsigned)number);
            }
            return 0;
        }
    }

    int free_idx = -1;
    for (int i = DEFAULT_ACCOUNT_COUNT; i < ACCOUNT_COUNT; ++i) {
        if (!g_account_active[i]) {
            free_idx = i;
            break;
        }
    }
    if (free_idx < 0) {
        if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Account table is full (max %d accounts).", ACCOUNT_COUNT);
        return 0;
    }

    snprintf(g_char_names[free_idx], sizeof(g_char_names[free_idx]), "%s", clean_name);
    snprintf(g_passwords[free_idx], sizeof(g_passwords[free_idx]), "%s", password);
    g_account_active[free_idx] = 1;
    g_accounts[free_idx].player_index = (uint8_t)free_idx;
    g_accounts[free_idx].number = number;
    g_accounts[free_idx].character = g_char_names[free_idx];
    g_accounts[free_idx].creature_id = 0x10000001u + (uint32_t)free_idx;
    g_accounts[free_idx].look_head = (uint8_t)(60 + (free_idx * 7) % 50);
    g_accounts[free_idx].look_body = (uint8_t)(65 + (free_idx * 11) % 50);
    g_accounts[free_idx].look_legs = (uint8_t)(55 + (free_idx * 13) % 50);
    g_accounts[free_idx].look_feet = 76;

    save_accounts_file();
    return &g_accounts[free_idx];
}
