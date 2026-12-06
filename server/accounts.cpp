/*
 * accounts.cpp - see accounts.h
 */
#include "accounts.h"
#include "config.h"
#include "sha256.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(ESP_PLATFORM)
#include <esp_random.h>
#endif

#ifdef _WIN32
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#endif

static char g_accounts_path[512] = {0};
static char g_char_names[ACCOUNT_COUNT][32];
/* Built-in test accounts keep their plain password in memory only; every
 * registered account stores "$5$<16 hex salt>$<sha256(salt|password)>". */
#define PASSWORD_RECORD_CAP 96
static char g_passwords[ACCOUNT_COUNT][PASSWORD_RECORD_CAP];
static uint8_t g_account_active[ACCOUNT_COUNT];
static AccountRecord g_accounts[ACCOUNT_COUNT];
static int g_defaults_ready = 0;
static int g_batch_mode = 0;
static int g_batch_dirty = 0;

#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
#define ACC_HASH_SIZE 128
#else
#define ACC_HASH_SIZE 2048
#endif
#define ACC_HASH_MASK (ACC_HASH_SIZE - 1)
static int16_t g_acc_num_ht[ACC_HASH_SIZE];
static int16_t g_acc_name_ht[ACC_HASH_SIZE];
static int g_acc_free_hint = DEFAULT_ACCOUNT_COUNT;

static inline uint32_t acc_num_hash(uint32_t number)
{
    uint32_t h = number * 2654435761u;
    return (h ^ (h >> 16)) & (uint32_t)ACC_HASH_MASK;
}

static inline uint32_t acc_name_hash_ci(const char* name)
{
    uint32_t h = 2166136261u;
    for (const unsigned char* p = (const unsigned char*)name; *p; ++p) {
        unsigned char c = *p;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        h = (h ^ c) * 16777619u;
    }
    return (h ^ (h >> 16)) & (uint32_t)ACC_HASH_MASK;
}

static void acc_hash_clear(void)
{
    memset(g_acc_num_ht, 0xFF, sizeof(g_acc_num_ht));
    memset(g_acc_name_ht, 0xFF, sizeof(g_acc_name_ht));
    g_acc_free_hint = DEFAULT_ACCOUNT_COUNT;
}

static void acc_hash_insert(int idx)
{
    if (idx < 0 || idx >= ACCOUNT_COUNT || !g_account_active[idx]) return;
    uint32_t num = g_accounts[idx].number;
    uint32_t slot = acc_num_hash(num);
    for (int probe = 0; probe < ACC_HASH_SIZE; ++probe) {
        int16_t cur = g_acc_num_ht[slot];
        if (cur < 0) {
            g_acc_num_ht[slot] = (int16_t)idx;
            break;
        }
        if (g_accounts[cur].number == num) {
            if (idx < (int)cur) {
                g_acc_num_ht[slot] = (int16_t)idx;
            }
            break;
        }
        slot = (slot + 1u) & (uint32_t)ACC_HASH_MASK;
    }

    const char* cname = g_char_names[idx];
    if (cname[0]) {
        uint32_t nslot = acc_name_hash_ci(cname);
        for (int probe = 0; probe < ACC_HASH_SIZE; ++probe) {
            int16_t cur = g_acc_name_ht[nslot];
            if (cur < 0) {
                g_acc_name_ht[nslot] = (int16_t)idx;
                break;
            }
            if (strcasecmp(g_char_names[cur], cname) == 0) {
                if (idx < (int)cur) {
                    g_acc_name_ht[nslot] = (int16_t)idx;
                }
                break;
            }
            nslot = (nslot + 1u) & (uint32_t)ACC_HASH_MASK;
        }
    }
}

static void ensure_defaults(void)
{
    if (g_defaults_ready) {
        return;
    }
    memset(g_char_names, 0, sizeof(g_char_names));
    memset(g_passwords, 0, sizeof(g_passwords));
    memset(g_account_active, 0, sizeof(g_account_active));
    memset(g_accounts, 0, sizeof(g_accounts));
    acc_hash_clear();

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
        g_accounts[i].player_index = (uint16_t)i;
        g_accounts[i].number = kDefaults[i].number;
        g_accounts[i].character = g_char_names[i];
        g_accounts[i].creature_id = 0x10000001u + (uint32_t)i;
        g_accounts[i].look_head = kDefaults[i].head;
        g_accounts[i].look_body = kDefaults[i].body;
        g_accounts[i].look_legs = kDefaults[i].legs;
        g_accounts[i].look_feet = kDefaults[i].feet;
        acc_hash_insert(i);
    }
    g_defaults_ready = 1;
}

static uint32_t random_word(void)
{
#if defined(ESP_PLATFORM)
    return esp_random();
#else
    static uint32_t state = 0;
    if (state == 0) {
        state = (uint32_t)time(0) ^ ((uint32_t)clock() << 16) ^
                (uint32_t)(size_t)&state;
        if (state == 0) state = 0x6D2B79F5u;
    }
    /* xorshift32, seeded from time, clock and the address space layout */
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
#endif
}

static void password_digest(const char* salt, const char* password, char out[65])
{
    char material[16 + 1 + 64];
    int n = snprintf(material, sizeof(material), "%s|%s", salt, password);
    if (n < 0) n = 0;
    if ((size_t)n >= sizeof(material)) n = (int)sizeof(material) - 1;
    sha256_hex(material, (size_t)n, out);
}

static void make_password_record(const char* password, char out[PASSWORD_RECORD_CAP])
{
    char salt[17];
    snprintf(salt, sizeof(salt), "%08x%08x", (unsigned)random_word(), (unsigned)random_word());
    char digest[65];
    password_digest(salt, password, digest);
    snprintf(out, PASSWORD_RECORD_CAP, "$5$%s$%s", salt, digest);
}

/* Compares without an early exit so the reply time does not reveal how
 * much of a guess matched. */
static int constant_time_equal(const char* a, const char* b)
{
    size_t la = strlen(a), lb = strlen(b);
    unsigned diff = (unsigned)(la ^ lb);
    for (size_t i = 0; i < la && i < lb; ++i) {
        diff |= (unsigned)(unsigned char)(a[i] ^ b[i]);
    }
    return diff == 0;
}

static int password_matches(const char* record, const char* password)
{
    if (!record || !password) {
        return 0;
    }
    if (strncmp(record, "$5$", 3) == 0 && strlen(record) == 3 + 16 + 1 + 64 &&
        record[19] == '$') {
        char salt[17];
        memcpy(salt, record + 3, 16);
        salt[16] = '\0';
        char digest[65];
        password_digest(salt, password, digest);
        return constant_time_equal(record + 20, digest);
    }
    return constant_time_equal(record, password);
}

/* Written to a temporary file first so a crash or power loss mid-write
 * (likely on an ESP32) can never truncate the account table. */
static void save_accounts_file(void)
{
    if (!g_accounts_path[0]) {
        return;
    }
    if (g_batch_mode) {
        g_batch_dirty = 1;
        return;
    }
    g_batch_dirty = 0;
    char tmp_path[sizeof(g_accounts_path) + 8];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", g_accounts_path);
    FILE* f = fopen(tmp_path, "wb");
    if (!f) {
        return;
    }
    char io_buf[16384];
    setvbuf(f, io_buf, _IOFBF, sizeof(io_buf));
    int ok = 1;
    for (int i = DEFAULT_ACCOUNT_COUNT; i < ACCOUNT_COUNT; ++i) {
        if (!g_account_active[i]) {
            continue;
        }
        if (fprintf(f, "%d|%u|%s|%s\n", i, (unsigned)g_accounts[i].number,
                    g_passwords[i], g_char_names[i]) < 0) {
            ok = 0;
        }
    }
    if (fclose(f) != 0) {
        ok = 0;
    }
    if (!ok) {
        remove(tmp_path);
        return;
    }
    remove(g_accounts_path);
    rename(tmp_path, g_accounts_path);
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
        /* A save interrupted after the old file was removed */
        char tmp_path[sizeof(g_accounts_path) + 8];
        snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", g_accounts_path);
        f = fopen(tmp_path, "rb");
        if (!f) {
            return;
        }
    }
    int upgraded = 0;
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
        if (strncmp(pass, "$5$", 3) == 0) {
            snprintf(g_passwords[idx], sizeof(g_passwords[idx]), "%s", pass);
        } else {
            /* accounts.dat from before hashing: upgrade in place */
            make_password_record(pass, g_passwords[idx]);
            upgraded = 1;
        }
        g_account_active[idx] = 1;
        g_accounts[idx].player_index = (uint16_t)idx;
        g_accounts[idx].number = acc_num;
        g_accounts[idx].character = g_char_names[idx];
        g_accounts[idx].creature_id = 0x10000001u + (uint32_t)idx;
        g_accounts[idx].look_head = (uint8_t)(60 + (idx * 7) % 50);
        g_accounts[idx].look_body = (uint8_t)(65 + (idx * 11) % 50);
        g_accounts[idx].look_legs = (uint8_t)(55 + (idx * 13) % 50);
        g_accounts[idx].look_feet = 76;
        acc_hash_insert(idx);
    }
    fclose(f);
    if (upgraded) {
        save_accounts_file();
    }
}

void accounts_wipe_to_defaults(void)
{
    char saved_path[sizeof(g_accounts_path)];
    memcpy(saved_path, g_accounts_path, sizeof(saved_path));
    g_defaults_ready = 0;
    g_batch_dirty = 0;
    ensure_defaults();
    memcpy(g_accounts_path, saved_path, sizeof(g_accounts_path));
    if (g_accounts_path[0]) {
        char tmp_path[sizeof(g_accounts_path) + 8];
        snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", g_accounts_path);
        remove(tmp_path);
        remove(g_accounts_path);
    }
}

void accounts_set_batch_mode(int batch)
{
    g_batch_mode = batch ? 1 : 0;
    if (!g_batch_mode && g_batch_dirty) {
        save_accounts_file();
    }
}

/* ---- failed-login throttling ----------------------------------------- */

#define LOGIN_GUARD_SLOTS 16

struct LoginGuardEntry {
    uint32_t key;
    uint8_t  used;
    uint8_t  failures;
    uint32_t first_failure_ms;
    uint32_t blocked_until_ms;
};

static LoginGuardEntry g_ip_guard[LOGIN_GUARD_SLOTS];
static LoginGuardEntry g_account_guard[LOGIN_GUARD_SLOTS];

static uint32_t ip_key(const char* peer_ip)
{
    uint32_t h = 2166136261u;               /* FNV-1a */
    for (const char* p = peer_ip ? peer_ip : ""; *p; ++p) {
        h = (h ^ (uint8_t)*p) * 16777619u;
    }
    return h ? h : 1;
}

static LoginGuardEntry* guard_find(LoginGuardEntry* table, uint32_t key, int create,
                                   uint32_t now_ms)
{
    LoginGuardEntry* victim = 0;
    for (int i = 0; i < LOGIN_GUARD_SLOTS; ++i) {
        LoginGuardEntry* e = &table[i];
        if (e->used && e->key == key) {
            return e;
        }
        /* reuse a free slot, else the one whose failures are oldest */
        if (!e->used) {
            if (!victim || victim->used) victim = e;
        } else if (victim && victim->used &&
                   (int32_t)(now_ms - e->first_failure_ms) >
                   (int32_t)(now_ms - victim->first_failure_ms) &&
                   (int32_t)(e->blocked_until_ms - now_ms) <= 0) {
            victim = e;
        } else if (!victim && (int32_t)(e->blocked_until_ms - now_ms) <= 0) {
            victim = e;
        }
    }
    if (!create || !victim) {
        return 0;
    }
    memset(victim, 0, sizeof(*victim));
    victim->used = 1;
    victim->key = key;
    return victim;
}

static int guard_blocked(LoginGuardEntry* table, uint32_t key, uint32_t now_ms)
{
    LoginGuardEntry* e = guard_find(table, key, 0, now_ms);
    return e && e->blocked_until_ms && (int32_t)(e->blocked_until_ms - now_ms) > 0;
}

static void guard_failure(LoginGuardEntry* table, uint32_t key, unsigned limit,
                          uint32_t block_ms, uint32_t now_ms)
{
    LoginGuardEntry* e = guard_find(table, key, 1, now_ms);
    if (!e) {
        return;
    }
    if (e->failures == 0 ||
        (int32_t)(now_ms - e->first_failure_ms) > (int32_t)LOGIN_FAILURE_WINDOW_MS) {
        e->failures = 0;
        e->first_failure_ms = now_ms;
    }
    if (e->failures < 255) {
        ++e->failures;
    }
    if (e->failures >= limit) {
        e->blocked_until_ms = now_ms + block_ms;
        if (e->blocked_until_ms == 0) e->blocked_until_ms = 1;
        e->failures = 0;
    }
}

const char* login_guard_check(const char* peer_ip, uint32_t account, uint32_t now_ms)
{
    if (guard_blocked(g_ip_guard, ip_key(peer_ip), now_ms)) {
        return "IP address blocked for 30 minutes. Please wait.";
    }
    if (account && guard_blocked(g_account_guard, account, now_ms)) {
        return "Account disabled for five minutes. Please wait.";
    }
    return 0;
}

void login_guard_result(const char* peer_ip, uint32_t account, int success, uint32_t now_ms)
{
    if (success) {
        LoginGuardEntry* e = guard_find(g_ip_guard, ip_key(peer_ip), 0, now_ms);
        if (e) e->used = 0;
        e = guard_find(g_account_guard, account, 0, now_ms);
        if (e) e->used = 0;
        return;
    }
    guard_failure(g_ip_guard, ip_key(peer_ip), LOGIN_IP_MAX_FAILURES,
                  LOGIN_IP_BLOCK_MS, now_ms);
    if (account) {
        guard_failure(g_account_guard, account, LOGIN_ACCOUNT_MAX_FAILURES,
                      LOGIN_ACCOUNT_BLOCK_MS, now_ms);
    }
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
    uint32_t slot = acc_num_hash(number);
    for (int probe = 0; probe < ACC_HASH_SIZE; ++probe) {
        int16_t idx = g_acc_num_ht[slot];
        if (idx < 0) {
            return 0;
        }
        if (g_account_active[idx] && g_accounts[idx].number == number) {
            return &g_accounts[idx];
        }
        slot = (slot + 1u) & (uint32_t)ACC_HASH_MASK;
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

const AccountRecord* account_by_index(uint16_t index)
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
    uint32_t slot = acc_name_hash_ci(character);
    for (int probe = 0; probe < ACC_HASH_SIZE; ++probe) {
        int16_t idx = g_acc_name_ht[slot];
        if (idx < 0) {
            return 0;
        }
        if (g_account_active[idx] && strcasecmp(g_accounts[idx].character, character) == 0) {
            return &g_accounts[idx];
        }
        slot = (slot + 1u) & (uint32_t)ACC_HASH_MASK;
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
    const AccountRecord* rec = account_by_number(number);
    if (rec && password_matches(g_passwords[rec->player_index], password)) {
        return rec;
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
    const AccountRecord* rec = account_by_name(character);
    if (rec && rec->number == number &&
        password_matches(g_passwords[rec->player_index], password)) {
        return rec;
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

    /* Classic Tibia names: letters with single spaces, every word starting
     * with a capital ("john doe" becomes "John Doe"). */
    char clean_name[32];
    int clen = 0;
    int word_start = 1;
    while (*character == ' ' || *character == '\t') ++character;
    for (const char* p = character; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c == ' ') {
            if (!word_start) {
                if (clen >= 24) break;
                clean_name[clen++] = ' ';
            }
            word_start = 1;
            continue;
        }
        if (!isalpha(c)) {
            if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Character name may only contain letters and spaces.");
            return 0;
        }
        if (clen >= 24) {
            if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Character name must be 2 to 24 characters.");
            return 0;
        }
        clean_name[clen++] = (char)(word_start ? toupper(c) : c);
        word_start = 0;
    }
    while (clen > 0 && clean_name[clen - 1] == ' ') --clen;
    clean_name[clen] = '\0';
    if (clen < 2) {
        if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Character name must be 2 to 24 characters.");
        return 0;
    }
    static const char* const reserved[] = { "GM ", "CM ", "God ", "Tutor ", "Gamemaster", "Admin" };
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i) {
        if (strncasecmp(clean_name, reserved[i], strlen(reserved[i])) == 0) {
            if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "This name is reserved.");
            return 0;
        }
    }

    const AccountRecord* by_num = account_by_number(number);
    const AccountRecord* by_name = account_by_name(clean_name);

    /* Registering an existing character again is only an idempotent no-op
     * for its owner; it never changes the password. */
    if (by_name && by_name->number == number &&
        password_matches(g_passwords[by_name->player_index], password)) {
        return by_name;
    }
    if (by_name) {
        if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Character name '%s' is already taken.", clean_name);
        return 0;
    }
    /* If account number already exists, allow adding another character to it if the password matches */
    if (by_num) {
        if (!password_matches(g_passwords[by_num->player_index], password)) {
            if (err_buf && err_cap > 0) {
                snprintf(err_buf, (size_t)err_cap,
                         "Account %u already exists. Enter its existing password to add another character to it.",
                         (unsigned)number);
            }
            return 0;
        }
    }

    int free_idx = -1;
    if (g_acc_free_hint < DEFAULT_ACCOUNT_COUNT) g_acc_free_hint = DEFAULT_ACCOUNT_COUNT;
    for (int i = g_acc_free_hint; i < ACCOUNT_COUNT; ++i) {
        if (!g_account_active[i]) {
            free_idx = i;
            g_acc_free_hint = i + 1;
            break;
        }
    }
    if (free_idx < 0) {
        for (int i = DEFAULT_ACCOUNT_COUNT; i < g_acc_free_hint && i < ACCOUNT_COUNT; ++i) {
            if (!g_account_active[i]) {
                free_idx = i;
                g_acc_free_hint = i + 1;
                break;
            }
        }
    }
    if (free_idx < 0) {
        if (err_buf && err_cap > 0) snprintf(err_buf, (size_t)err_cap, "Account table is full (max %d accounts).", ACCOUNT_COUNT);
        return 0;
    }

    snprintf(g_char_names[free_idx], sizeof(g_char_names[free_idx]), "%s", clean_name);
    make_password_record(password, g_passwords[free_idx]);
    g_account_active[free_idx] = 1;
    g_accounts[free_idx].player_index = (uint16_t)free_idx;
    g_accounts[free_idx].number = number;
    g_accounts[free_idx].character = g_char_names[free_idx];
    g_accounts[free_idx].creature_id = 0x10000001u + (uint32_t)free_idx;
    g_accounts[free_idx].look_head = (uint8_t)(60 + (free_idx * 7) % 50);
    g_accounts[free_idx].look_body = (uint8_t)(65 + (free_idx * 11) % 50);
    g_accounts[free_idx].look_legs = (uint8_t)(55 + (free_idx * 13) % 50);
    g_accounts[free_idx].look_feet = 76;
    acc_hash_insert(free_idx);

    save_accounts_file();
    return &g_accounts[free_idx];
}
