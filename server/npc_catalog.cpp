/* npc_catalog.cpp - see npc_catalog.h */
#include "npc_catalog.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#endif

#define NPC_PATH_CAPACITY 512
#define NPC_LINE_CAPACITY 1536
#define NPC_ERROR_CAPACITY 256
#if defined(ESP_PLATFORM)
#define NPC_SCRIPT_POOL_CAPACITY 262144
#else
#define NPC_SCRIPT_POOL_CAPACITY 1048576
#endif

struct NpcRuleAction {
    char response[1024];
    uint8_t has_response;
    uint8_t idle;
    uint8_t topic;
    uint8_t set_topic;
    uint8_t data;
    uint8_t set_data;
    uint16_t trade_type;
    uint8_t set_type;
    uint32_t trade_amount;
    uint8_t set_amount;
    uint32_t trade_price;
    uint8_t set_price;
    uint16_t action_flags;
    uint16_t create_type;
    uint16_t delete_type;
    uint16_t profession;
    uint16_t start_x;
    uint16_t start_y;
    uint8_t  start_z;
    uint16_t teleport_x;
    uint16_t teleport_y;
    uint8_t  teleport_z;
    uint8_t  effect_opp;
    uint16_t quest_id;
    uint8_t  quest_value;
    uint16_t spell_id;
    uint16_t target_hp;
};

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
static NpcDefinition* g_definitions = NULL;
static char* g_script_pool = NULL;
#else
static NpcDefinition g_definitions[NPC_CATALOG_MAX_NPCS];
static char g_script_pool[NPC_SCRIPT_POOL_CAPACITY];
#endif
static uint32_t g_script_pool_used;
static char g_npc_dir[NPC_PATH_CAPACITY];
static char g_last_error[NPC_ERROR_CAPACITY];
static unsigned g_count;
static int g_ready;

static const char* find_arrow(const char* line);

static char ascii_lower(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static int ascii_is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int ascii_is_word(char c)
{
    c = ascii_lower(c);
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
}

static int ascii_equal(const char* a, const char* b)
{
    if (!a || !b) {
        return 0;
    }
    while (*a && *b && ascii_lower(*a) == ascii_lower(*b)) {
        ++a;
        ++b;
    }
    return *a == 0 && *b == 0;
}

static int ascii_starts_with(const char* text, const char* prefix)
{
    while (*prefix && *text && ascii_lower(*text) == ascii_lower(*prefix)) {
        ++text;
        ++prefix;
    }
    return *prefix == 0;
}

static char* trim(char* text)
{
    char* end;
    while (*text && ascii_is_space(*text)) {
        ++text;
    }
    end = text + strlen(text);
    while (end > text && ascii_is_space(end[-1])) {
        --end;
    }
    *end = 0;
    return text;
}

static void set_error(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(g_last_error, sizeof(g_last_error), format, args);
    va_end(args);
    g_last_error[sizeof(g_last_error) - 1] = 0;
}

static void clear_error(void)
{
    g_last_error[0] = 0;
}

static int copy_text(char* out, unsigned capacity, const char* text)
{
    size_t length;
    if (!out || capacity == 0 || !text) {
        return 0;
    }
    length = strlen(text);
    if (length >= capacity) {
        return 0;
    }
    memcpy(out, text, length + 1);
    return 1;
}

static int join_path(char* out, unsigned capacity,
                     const char* left, const char* right)
{
    size_t length;
    int separator;
    int written;
    if (!out || capacity == 0 || !left || !left[0] || !right || !right[0]) {
        return 0;
    }
    length = strlen(left);
    separator = left[length - 1] != '/' && left[length - 1] != '\\';
    written = snprintf(out, capacity, separator ? "%s/%s" : "%s%s",
                       left, right);
    return written > 0 && written < (int)capacity;
}

static int has_npc_extension(const char* file_name)
{
    size_t length = file_name ? strlen(file_name) : 0;
    return length > 4 && file_name[length - 4] == '.' &&
           ascii_lower(file_name[length - 3]) == 'n' &&
           ascii_lower(file_name[length - 2]) == 'p' &&
           ascii_lower(file_name[length - 1]) == 'c';
}

static int parse_quoted(const char* value, char* out, unsigned capacity)
{
    unsigned length = 0;
    while (*value && ascii_is_space(*value)) {
        ++value;
    }
    if (*value++ != '"') {
        return 0;
    }
    while (*value && *value != '"') {
        char c = *value++;
        if (c == '\\' && *value) {
            c = *value++;
        }
        if (length + 1 >= capacity) {
            return 0;
        }
        out[length++] = c;
    }
    if (*value != '"') {
        return 0;
    }
    out[length] = 0;
    return length != 0;
}

static int parse_unsigned(const char* value, unsigned maximum,
                          unsigned* result)
{
    char* end;
    unsigned long parsed;
    while (*value && ascii_is_space(*value)) {
        ++value;
    }
    errno = 0;
    parsed = strtoul(value, &end, 10);
    if (errno || end == value || parsed > maximum) {
        return 0;
    }
    while (*end && ascii_is_space(*end)) {
        ++end;
    }
    if (*end) {
        return 0;
    }
    *result = (unsigned)parsed;
    return 1;
}

static int parse_outfit(const char* value, NpcOutfitDefinition* outfit)
{
    unsigned type, a, b, c, d;
    int consumed = 0;
    memset(outfit, 0, sizeof(*outfit));
    if (sscanf(value, " ( %u , %u - %u - %u - %u ) %n",
               &type, &a, &b, &c, &d, &consumed) == 5) {
        const char* rest = value + consumed;
        while (*rest && ascii_is_space(*rest)) ++rest;
        if (*rest || type > 0xFFFFu || a > 255u || b > 255u ||
            c > 255u || d > 255u) {
            return 0;
        }
        outfit->look_type = (uint16_t)type;
        outfit->colors[0] = (uint8_t)a;
        outfit->colors[1] = (uint8_t)b;
        outfit->colors[2] = (uint8_t)c;
        outfit->colors[3] = (uint8_t)d;
        return 1;
    }
    consumed = 0;
    if (sscanf(value, " ( %u , %u ) %n", &type, &a, &consumed) == 2) {
        const char* rest = value + consumed;
        while (*rest && ascii_is_space(*rest)) ++rest;
        if (*rest || type > 0xFFFFu || a > 0xFFFFu || type != 0) {
            return 0;
        }
        outfit->look_type = 0;
        outfit->look_item = (uint16_t)a;
        return 1;
    }
    return 0;
}

static int parse_home(const char* value, uint16_t* x, uint16_t* y, uint8_t* z)
{
    unsigned px, py, pz;
    int consumed = 0;
    if (sscanf(value, " [ %u , %u , %u ] %n",
               &px, &py, &pz, &consumed) != 3) {
        return 0;
    }
    const char* rest = value + consumed;
    while (*rest && ascii_is_space(*rest)) ++rest;
    if (*rest || px > 0xFFFFu || py > 0xFFFFu || pz > 255u) {
        return 0;
    }
    *x = (uint16_t)px;
    *y = (uint16_t)py;
    *z = (uint8_t)pz;
    return 1;
}

struct NdbCacheEntry {
    char     name[NPC_CATALOG_FILE_CAPACITY];
    uint32_t offset;
    uint32_t length;
};
static NdbCacheEntry g_ndb_cache[64];
static int g_ndb_cache_count = 0;

static void cache_ndb_lines(const char* ndb_name, uint32_t start_offset, int* can_cache)
{
    if (!*can_cache) {
        return;
    }
    for (int i = 0; i < g_ndb_cache_count; ++i) {
        if (ascii_equal(g_ndb_cache[i].name, ndb_name)) {
            uint32_t len = g_ndb_cache[i].length;
            if (g_script_pool_used + len > NPC_SCRIPT_POOL_CAPACITY) {
                g_script_pool_used = start_offset;
                *can_cache = 0;
                return;
            }
            if (len > 0) {
                memmove(g_script_pool + g_script_pool_used,
                        g_script_pool + g_ndb_cache[i].offset, len);
                g_script_pool_used += len;
            }
            return;
        }
    }
    char ndb_path[NPC_PATH_CAPACITY];
    char ndb_line[NPC_LINE_CAPACITY];
    if (!join_path(ndb_path, sizeof(ndb_path), g_npc_dir, ndb_name)) {
        return;
    }
    FILE* nf = fopen(ndb_path, "rb");
    if (!nf) {
        return;
    }
    uint32_t ndb_start = g_script_pool_used;
    while (*can_cache && fgets(ndb_line, sizeof(ndb_line), nf)) {
        char* content = trim(ndb_line);
        if (!find_arrow(content)) {
            continue;
        }
        size_t len = strlen(content);
        if (g_script_pool_used + (uint32_t)len + 1u > NPC_SCRIPT_POOL_CAPACITY) {
            g_script_pool_used = start_offset;
            *can_cache = 0;
            break;
        }
        memcpy(g_script_pool + g_script_pool_used, content, len + 1);
        g_script_pool_used += (uint32_t)len + 1u;
    }
    fclose(nf);
    if (*can_cache && g_ndb_cache_count < 64) {
        copy_text(g_ndb_cache[g_ndb_cache_count].name,
                  sizeof(g_ndb_cache[g_ndb_cache_count].name), ndb_name);
        g_ndb_cache[g_ndb_cache_count].offset = ndb_start;
        g_ndb_cache[g_ndb_cache_count].length = g_script_pool_used - ndb_start;
        ++g_ndb_cache_count;
    }
}

static int read_definition_header(const char* file_name,
                                  NpcDefinition* definition,
                                  int* in_rookgaard)
{
    enum {
        GOT_NAME = 1, GOT_SEX = 2, GOT_RACE = 4, GOT_OUTFIT = 8,
        GOT_HOME = 16, GOT_RADIUS = 32, GOT_GO = 64, GOT_BEHAVIOUR = 128
    };
    char path[NPC_PATH_CAPACITY];
    char line[NPC_LINE_CAPACITY];
    unsigned got = 0;
    unsigned line_number = 0;
    FILE* file;

    memset(definition, 0, sizeof(*definition));
    definition->radius = 2;
    definition->go_strength = 10;
    *in_rookgaard = 0;
    if (!copy_text(definition->file_name, sizeof(definition->file_name),
                   file_name) ||
        !join_path(path, sizeof(path), g_npc_dir, file_name)) {
        set_error("NPC path is too long: %s", file_name);
        return 0;
    }
    file = fopen(path, "rb");
    if (!file) {
        set_error("cannot open NPC definition: %s", path);
        return 0;
    }

    while (fgets(line, sizeof(line), file)) {
        char* property;
        char* value;
        char* equal;
        unsigned parsed;
        ++line_number;
        if (!strchr(line, '\n') && !feof(file)) {
            fclose(file);
            set_error("%s:%u: NPC header line is too long", file_name,
                      line_number);
            return 0;
        }
        property = trim(line);
        if (!property[0] || property[0] == '#') {
            continue;
        }
        equal = strchr(property, '=');
        if (!equal) {
            fclose(file);
            set_error("%s:%u: invalid NPC property", file_name, line_number);
            return 0;
        }
        *equal = 0;
        value = trim(equal + 1);
        property = trim(property);

        if (ascii_equal(property, "Name")) {
            if (!parse_quoted(value, definition->name,
                              sizeof(definition->name))) {
                fclose(file);
                set_error("%s:%u: invalid NPC Name", file_name, line_number);
                return 0;
            }
            got |= GOT_NAME;
        } else if (ascii_equal(property, "Sex")) {
            if (ascii_equal(value, "male")) {
                definition->sex = NPC_SEX_MALE;
            } else if (ascii_equal(value, "female")) {
                definition->sex = NPC_SEX_FEMALE;
            } else {
                fclose(file);
                set_error("%s:%u: invalid NPC Sex", file_name, line_number);
                return 0;
            }
            got |= GOT_SEX;
        } else if (ascii_equal(property, "Race")) {
            if (!parse_unsigned(value, 0xFFFFu, &parsed)) {
                fclose(file);
                set_error("%s:%u: invalid NPC Race", file_name, line_number);
                return 0;
            }
            definition->race = (uint16_t)parsed;
            got |= GOT_RACE;
        } else if (ascii_equal(property, "Outfit")) {
            if (!parse_outfit(value, &definition->outfit)) {
                fclose(file);
                set_error("%s:%u: invalid NPC Outfit", file_name, line_number);
                return 0;
            }
            got |= GOT_OUTFIT;
        } else if (ascii_equal(property, "Home")) {
            if (!parse_home(value, &definition->home_x,
                            &definition->home_y, &definition->home_z)) {
                fclose(file);
                set_error("%s:%u: invalid NPC Home", file_name, line_number);
                return 0;
            }
            got |= GOT_HOME;
        } else if (ascii_equal(property, "Radius")) {
            if (!parse_unsigned(value, 255u, &parsed)) {
                fclose(file);
                set_error("%s:%u: invalid NPC Radius", file_name, line_number);
                return 0;
            }
            definition->radius = (uint8_t)parsed;
            got |= GOT_RADIUS;
        } else if (ascii_equal(property, "GoStrength")) {
            if (!parse_unsigned(value, 0xFFFFu, &parsed)) {
                fclose(file);
                set_error("%s:%u: invalid NPC GoStrength", file_name,
                          line_number);
                return 0;
            }
            definition->go_strength = (uint16_t)parsed;
            got |= GOT_GO;
        } else if (ascii_equal(property, "Behaviour")) {
            got |= GOT_BEHAVIOUR;
            break;
        } else {
            fclose(file);
            set_error("%s:%u: unknown NPC property", file_name, line_number);
            return 0;
        }
    }
    if (ferror(file)) {
        fclose(file);
        set_error("cannot read NPC definition: %s", path);
        return 0;
    }
    if ((got & (GOT_NAME | GOT_SEX | GOT_RACE | GOT_OUTFIT | GOT_HOME | GOT_BEHAVIOUR)) !=
        (GOT_NAME | GOT_SEX | GOT_RACE | GOT_OUTFIT | GOT_HOME | GOT_BEHAVIOUR)) {
        fclose(file);
        set_error("%s: required NPC header field is missing", file_name);
        return 0;
    }
    {
        uint32_t speed = (uint32_t)definition->go_strength * 2u + 80u;
        definition->speed = (uint16_t)(speed > 0xFFFFu ? 0xFFFFu : speed);
    }
    *in_rookgaard = definition->home_x >= NPC_ROOK_MIN_X &&
                    definition->home_x <= NPC_ROOK_MAX_X &&
                    definition->home_y >= NPC_ROOK_MIN_Y &&
                    definition->home_y <= NPC_ROOK_MAX_Y;
    if (ascii_equal(definition->name, "Suzy") ||
        ascii_equal(definition->name, "Eva") ||
        ascii_equal(definition->name, "Naji") ||
        ascii_equal(definition->name, "Rokyn") ||
        ascii_equal(definition->name, "Briasol") ||
        ascii_equal(definition->name, "Ebenizer") ||
        ascii_equal(definition->name, "Paulie") ||
        ascii_equal(definition->name, "Ferks") ||
        ascii_equal(definition->name, "Muzir") ||
        ascii_equal(definition->name, "Tesha") ||
        ascii_equal(definition->name, "Tezila")) {
        definition->is_banker = 1;
    }
    {
        uint32_t start_offset = g_script_pool_used;
        int can_cache = 1;
#if defined(ESP_PLATFORM)
        if (!g_script_pool) can_cache = 0;
#endif
        while (fgets(line, sizeof(line), file)) {
            char* content = trim(line);
            if (content[0] == '@' && content[1] == '"') {
                char ndb_name[NPC_CATALOG_FILE_CAPACITY];
                if (parse_quoted(content + 1, ndb_name, sizeof(ndb_name))) {
                    if (ascii_equal(ndb_name, "gen-bank.ndb")) {
                        definition->is_banker = 1;
                    }
                    cache_ndb_lines(ndb_name, start_offset, &can_cache);
                }
                continue;
            }
            if (!can_cache || !find_arrow(content)) {
                continue;
            }
            size_t len = strlen(content);
            if (g_script_pool_used + (uint32_t)len + 1u > NPC_SCRIPT_POOL_CAPACITY) {
                g_script_pool_used = start_offset;
                can_cache = 0;
                continue;
            }
            memcpy(g_script_pool + g_script_pool_used, content, len + 1);
            g_script_pool_used += (uint32_t)len + 1u;
        }
        if (can_cache && !ferror(file)) {
            definition->script_offset = start_offset;
            definition->script_length = g_script_pool_used - start_offset;
            definition->script_cached = 1;
        } else {
            g_script_pool_used = start_offset;
        }
    }
    fclose(file);
    return 1;
}

static int add_definition(const char* file_name)
{
    NpcDefinition definition;
    int in_rookgaard;
    if (!read_definition_header(file_name, &definition, &in_rookgaard)) {
        return 0;
    }
    (void)in_rookgaard;
    if (g_count >= NPC_CATALOG_MAX_NPCS) {
        set_error("too many NPC definitions (maximum %d)",
                  NPC_CATALOG_MAX_NPCS);
        return 0;
    }
    for (unsigned i = 0; i < g_count; ++i) {
        if (ascii_equal(g_definitions[i].file_name, definition.file_name)) {
            return 1;
        }
        if (g_definitions[i].home_x == definition.home_x &&
            g_definitions[i].home_y == definition.home_y &&
            g_definitions[i].home_z == definition.home_z) {
            ++definition.home_x;
        }
    }
    g_definitions[g_count++] = definition;
    return 1;
}

static int compare_npc_def(const NpcDefinition* a, const NpcDefinition* b)
{
    if (a->home_z != b->home_z) return (int)a->home_z - (int)b->home_z;
    if (a->home_x != b->home_x) return (int)a->home_x - (int)b->home_x;
    if (a->home_y != b->home_y) return (int)a->home_y - (int)b->home_y;
    return strcmp(a->file_name, b->file_name);
}

static void sort_definitions(void)
{
    for (unsigned i = 1; i < g_count; ++i) {
        NpcDefinition value = g_definitions[i];
        unsigned j = i;
        while (j > 0 && compare_npc_def(&g_definitions[j - 1], &value) > 0) {
            g_definitions[j] = g_definitions[j - 1];
            --j;
        }
        g_definitions[j] = value;
    }
}

static void invalidate_catalog(void)
{
#if defined(ESP_PLATFORM)
    if (!g_definitions) {
        g_definitions = (NpcDefinition*)heap_caps_calloc(
            NPC_CATALOG_MAX_NPCS, sizeof(NpcDefinition),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!g_definitions) {
            g_definitions = (NpcDefinition*)calloc(
                NPC_CATALOG_MAX_NPCS, sizeof(NpcDefinition));
        }
    }
    if (!g_script_pool) {
        g_script_pool = (char*)heap_caps_calloc(
            NPC_SCRIPT_POOL_CAPACITY, 1,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!g_script_pool) {
            g_script_pool = (char*)calloc(NPC_SCRIPT_POOL_CAPACITY, 1);
        }
    }
    if (g_definitions)
#endif
    {
        memset(g_definitions, 0, sizeof(NpcDefinition) * NPC_CATALOG_MAX_NPCS);
    }
    g_script_pool_used = 0;
    g_ndb_cache_count = 0;
    g_npc_dir[0] = 0;
    g_count = 0;
    g_ready = 0;
}

#if !defined(ESP_PLATFORM)
static uint64_t npc_compute_dir_fingerprint(const char* npc_dir)
{
    uint64_t xsum = (static_cast<uint64_t>(0x9E3779B9u) << 32) | 0x7F4A7C15u;
    uint64_t asum = (static_cast<uint64_t>(0xCBF29CE4u) << 32) | 0x84222325u;
    const uint64_t fnv_prime = (static_cast<uint64_t>(0x00000100u) << 32) | 0x000001B3u;
    uint32_t fcount = 0u;
#ifdef _WIN32
    static const char* const kPats[2] = { "*.npc", "*.ndb" };
    for (int pi = 0; pi < 2; ++pi) {
        char pattern[NPC_PATH_CAPACITY];
        if (!join_path(pattern, sizeof(pattern), npc_dir, kPats[pi])) {
            return 0u;
        }
        WIN32_FIND_DATAA data;
        HANDLE find = FindFirstFileExA(pattern, FindExInfoBasic, &data,
                                       FindExSearchNameMatch, 0,
                                       FIND_FIRST_EX_LARGE_FETCH);
        if (find == INVALID_HANDLE_VALUE) {
            if (pi == 0) return 0u;
            continue;
        }
        do {
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            uint64_t fh = (static_cast<uint64_t>(0xCBF29CE4u) << 32) | 0x84222325u;
            for (const unsigned char* p = (const unsigned char*)data.cFileName; *p; ++p) {
                unsigned char c = *p;
                if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
                fh = (fh ^ c) * fnv_prime;
            }
            fh = (fh ^ (uint64_t)data.nFileSizeLow) * fnv_prime;
            fh = (fh ^ (uint64_t)data.nFileSizeHigh) * fnv_prime;
            fh = (fh ^ (uint64_t)data.ftLastWriteTime.dwLowDateTime) * fnv_prime;
            fh = (fh ^ (uint64_t)data.ftLastWriteTime.dwHighDateTime) * fnv_prime;
            xsum ^= fh;
            asum += fh;
            ++fcount;
        } while (FindNextFileA(find, &data));
        FindClose(find);
    }
#else
    (void)npc_dir;
    (void)fnv_prime;
    return 0u;
#endif
    if (fcount == 0u) return 0u;
    uint64_t fp = (xsum ^ (asum * fnv_prime)) ^ ((uint64_t)fcount << 32) ^ (uint64_t)fcount;
    return fp ? fp : 1u;
}
#endif

int npc_catalog_init(const char* map_root)
{
    invalidate_catalog();
    clear_error();
    if (!map_root || !map_root[0] ||
        !join_path(g_npc_dir, sizeof(g_npc_dir), map_root, "npc")) {
        set_error("invalid NPC catalogue root");
        return 0;
    }

#if defined(ESP_PLATFORM)
    char cache_path[NPC_PATH_CAPACITY];
    cache_path[0] = '\0';
    if (join_path(cache_path, sizeof(cache_path), map_root, "npc_idx.bin")) {
        FILE* cf = fopen(cache_path, "rb");
        if (cf) {
            char magic[8];
            uint32_t count = 0, pool_used = 0;
            if (fread(magic, 1, 8, cf) == 8 && memcmp(magic, "NPCIDX01", 8) == 0 &&
                fread(&count, sizeof(uint32_t), 1, cf) == 1 &&
                count > 0 && count <= NPC_CATALOG_MAX_NPCS &&
                fread(&pool_used, sizeof(uint32_t), 1, cf) == 1 &&
                pool_used <= NPC_SCRIPT_POOL_CAPACITY &&
                fread(g_definitions, sizeof(NpcDefinition), count, cf) == count &&
                fread(g_script_pool, 1, pool_used, cf) == pool_used) {
                fclose(cf);
                g_count = count;
                g_script_pool_used = pool_used;
                g_ready = 1;
                clear_error();
                return 1;
            }
            fclose(cf);
        }
    }
#else
    char pc_cache_path[NPC_PATH_CAPACITY];
    pc_cache_path[0] = '\0';
    uint64_t pc_dir_fp = npc_compute_dir_fingerprint(g_npc_dir);
    if (pc_dir_fp != 0u &&
        join_path(pc_cache_path, sizeof(pc_cache_path), map_root, "npc_idx_pc.bin")) {
        FILE* cf = fopen(pc_cache_path, "rb");
        if (cf) {
            char magic[8];
            uint64_t cached_fp = 0u;
            uint32_t def_sz = 0u, count = 0u, pool_used = 0u;
            if (fread(magic, 1, 8, cf) == 8 && memcmp(magic, "NPCIDX02", 8) == 0 &&
                fread(&cached_fp, sizeof(uint64_t), 1, cf) == 1 && cached_fp == pc_dir_fp &&
                fread(&def_sz, sizeof(uint32_t), 1, cf) == 1 && def_sz == (uint32_t)sizeof(NpcDefinition) &&
                fread(&count, sizeof(uint32_t), 1, cf) == 1 &&
                count > 0u && count <= NPC_CATALOG_MAX_NPCS &&
                fread(&pool_used, sizeof(uint32_t), 1, cf) == 1 &&
                pool_used <= NPC_SCRIPT_POOL_CAPACITY &&
                fread(g_definitions, sizeof(NpcDefinition), count, cf) == count &&
                fread(g_script_pool, 1, pool_used, cf) == pool_used) {
                fclose(cf);
                g_count = count;
                g_script_pool_used = pool_used;
                g_ready = 1;
                clear_error();
                return 1;
            }
            fclose(cf);
        }
    }
#endif

#ifdef _WIN32
    {
        char pattern[NPC_PATH_CAPACITY];
        WIN32_FIND_DATAA data;
        HANDLE find;
        if (!join_path(pattern, sizeof(pattern), g_npc_dir, "*.npc")) {
            set_error("NPC catalogue path is too long");
            invalidate_catalog();
            return 0;
        }
        find = FindFirstFileExA(pattern, FindExInfoBasic, &data,
                                FindExSearchNameMatch, 0,
                                FIND_FIRST_EX_LARGE_FETCH);
        if (find == INVALID_HANDLE_VALUE) {
            set_error("cannot enumerate NPC directory: %s", g_npc_dir);
            invalidate_catalog();
            return 0;
        }
        do {
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                has_npc_extension(data.cFileName) &&
                !add_definition(data.cFileName)) {
                FindClose(find);
                invalidate_catalog();
                return 0;
            }
        } while (FindNextFileA(find, &data));
        FindClose(find);
    }
#else
    {
        DIR* directory = opendir(g_npc_dir);
        struct dirent* entry;
        if (!directory) {
            set_error("cannot enumerate NPC directory: %s", g_npc_dir);
            invalidate_catalog();
            return 0;
        }
        while ((entry = readdir(directory)) != 0) {
            if (has_npc_extension(entry->d_name) &&
                !add_definition(entry->d_name)) {
                closedir(directory);
                invalidate_catalog();
                return 0;
            }
        }
        closedir(directory);
    }
#endif

    if (g_count == 0) {
        set_error("no Rookgaard .npc files found in NPC directory");
        invalidate_catalog();
        return 0;
    }
    sort_definitions();
#if defined(ESP_PLATFORM)
    if (cache_path[0]) {
        FILE* cf = fopen(cache_path, "wb");
        if (cf) {
            uint32_t count = g_count;
            uint32_t pool_used = g_script_pool_used;
            fwrite("NPCIDX01", 1, 8, cf);
            fwrite(&count, sizeof(uint32_t), 1, cf);
            fwrite(&pool_used, sizeof(uint32_t), 1, cf);
            fwrite(g_definitions, sizeof(NpcDefinition), count, cf);
            fwrite(g_script_pool, 1, pool_used, cf);
            fclose(cf);
        }
    }
#else
    if (pc_dir_fp != 0u && pc_cache_path[0]) {
        char tmp_path[NPC_PATH_CAPACITY + 8];
        snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", pc_cache_path);
        FILE* cf = fopen(tmp_path, "wb");
        if (cf) {
            uint32_t def_sz = (uint32_t)sizeof(NpcDefinition);
            uint32_t count = g_count;
            uint32_t pool_used = g_script_pool_used;
            int ok = (fwrite("NPCIDX02", 1, 8, cf) == 8 &&
                      fwrite(&pc_dir_fp, sizeof(uint64_t), 1, cf) == 1 &&
                      fwrite(&def_sz, sizeof(uint32_t), 1, cf) == 1 &&
                      fwrite(&count, sizeof(uint32_t), 1, cf) == 1 &&
                      fwrite(&pool_used, sizeof(uint32_t), 1, cf) == 1 &&
                      fwrite(g_definitions, sizeof(NpcDefinition), count, cf) == count &&
                      fwrite(g_script_pool, 1, pool_used, cf) == pool_used);
            if (fclose(cf) == 0 && ok) {
                remove(pc_cache_path);
                rename(tmp_path, pc_cache_path);
            } else {
                remove(tmp_path);
            }
        }
    }
#endif
    g_ready = 1;
    clear_error();
    return 1;
}

int npc_catalog_ready(void)
{
    return g_ready;
}

unsigned npc_catalog_count(void)
{
    return g_count;
}

const NpcDefinition* npc_catalog_at(unsigned index)
{
    if (!g_ready || index >= g_count) {
        set_error("NPC catalogue index is out of range");
        return 0;
    }
    clear_error();
    return &g_definitions[index];
}

const NpcDefinition* npc_catalog_find_name(const char* name)
{
    if (!g_ready || !name || !name[0]) {
        set_error("invalid NPC name lookup");
        return 0;
    }
    const char c0 = ascii_lower(name[0]);
    const size_t name_len = strlen(name);
    for (unsigned i = 0; i < g_count; ++i) {
        if (ascii_lower(g_definitions[i].name[0]) == c0 &&
            ascii_equal(g_definitions[i].name, name)) {
            if (g_last_error[0]) clear_error();
            return &g_definitions[i];
        }
        const char* file = g_definitions[i].file_name;
        if (ascii_lower(file[0]) == c0) {
            const char* dot = strrchr(file, '.');
            size_t stem = dot ? (size_t)(dot - file) : strlen(file);
            if (name_len == stem) {
                size_t j = 1;
                while (j < stem && ascii_lower(name[j]) == ascii_lower(file[j])) {
                    ++j;
                }
                if (j == stem) {
                    if (g_last_error[0]) clear_error();
                    return &g_definitions[i];
                }
            }
        }
    }
    set_error("unknown Rookgaard NPC: %s", name);
    return 0;
}

static const char* find_arrow(const char* line)
{
    int quoted = 0;
    for (const char* p = line; p[0] && p[1]; ++p) {
        if (*p == '"' && (p == line || p[-1] != '\\')) {
            quoted = !quoted;
        }
        if (!quoted && p[0] == '-' && p[1] == '>') {
            return p;
        }
    }
    return 0;
}

static char* next_condition(char** cursor)
{
    char* begin = *cursor;
    char* p = begin;
    int quoted = 0;
    int parentheses = 0;
    while (*p) {
        if (*p == '"' && (p == begin || p[-1] != '\\')) {
            quoted = !quoted;
        } else if (!quoted && *p == '(') {
            ++parentheses;
        } else if (!quoted && *p == ')' && parentheses > 0) {
            --parentheses;
        } else if (!quoted && parentheses == 0 && *p == ',') {
            *p = 0;
            *cursor = p + 1;
            return trim(begin);
        }
        ++p;
    }
    *cursor = p;
    return trim(begin);
}

static const char* find_word_pattern(const char* text, const char* pattern,
                                     int require_end)
{
    size_t length = strlen(pattern);
    if (length == 0) {
        return text;
    }
    for (const char* p = text; *p; ++p) {
        size_t i = 0;
        if (p != text && ascii_is_word(p[-1])) {
            continue;
        }
        while (i < length && p[i] &&
               ascii_lower(p[i]) == ascii_lower(pattern[i])) {
            ++i;
        }
        if (i == length && (!require_end || !ascii_is_word(p[i]))) {
            return p;
        }
    }
    return 0;
}

static int match_text_condition(const char* condition, const char* text,
                                const char** text_cursor)
{
    char pattern[128];
    unsigned length = 0;
    int require_end = 0;
    const char* p = condition;
    if (*p++ != '"') {
        return 0;
    }
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\' && *p) c = *p++;
        if (length + 1 >= sizeof(pattern)) return 0;
        pattern[length++] = c;
    }
    if (*p != '"') return 0;
    if (length > 0 && pattern[length - 1] == '$') {
        require_end = 1;
        --length;
    }
    pattern[length] = 0;
    const char* found = find_word_pattern(*text_cursor, pattern, require_end);
    if (!found) return 0;
    const char* end = found + length;
    while (*end && ascii_is_word(*end)) ++end;
    *text_cursor = end;
    (void)text;
    return 1;
}

static int compare_level(const char* condition, uint16_t level)
{
    const char* p = condition + 5;
    int op = 0;
    unsigned long value;
    char* end;
    if (*p == '>' && p[1] == '=') { op = 1; p += 2; }
    else if (*p == '<' && p[1] == '=') { op = 2; p += 2; }
    else if (*p == '>' ) { op = 3; ++p; }
    else if (*p == '<' ) { op = 4; ++p; }
    else if (*p == '=' ) { op = 5; ++p; }
    else return 0;
    errno = 0;
    value = strtoul(p, &end, 10);
    if (errno || end == p || *trim(end)) return 0;
    switch (op) {
    case 1: return level >= value;
    case 2: return level <= value;
    case 3: return level > value;
    case 4: return level < value;
    default: return level == value;
    }
}

static int extract_first_number(const char* text, uint32_t* number)
{
    if (!text || !number) return 0;
    for (const char* p = text; *p; ++p) {
        if (*p >= '0' && *p <= '9' && (p == text || !ascii_is_word(p[-1]))) {
            char* end = 0;
            errno = 0;
            unsigned long val = strtoul(p, &end, 10);
            if (!errno && end != p) {
                *number = (uint32_t)val;
                return 1;
            }
        }
    }
    return 0;
}

struct NpcSpellInfo {
    uint16_t id;
    uint8_t  min_level;
    const char* name;
    const char* words;
};

static const NpcSpellInfo g_npc_spells[] = {
    { 1,  9, "Light Healing", "exura"},
    { 2, 11, "Intense Healing", "exura gran"},
    { 3, 20, "Ultimate Healing", "exura vita"},
    { 4, 15, "Intense Healing Rune", "adura gran"},
    { 5, 24, "Ultimate Healing Rune", "adura vita"},
    { 6, 14, "Haste", "utani hur"},
    { 7, 15, "Light Magic Missile", "adori"},
    { 8, 25, "Heavy Magic Missile", "adori gran"},
    { 9, 25, "Summon Creature", "utevo res"},
    {10,  8, "Light", "utevo lux"},
    {11, 13, "Great Light", "utevo gran lux"},
    {12, 16, "Convince Creature", "adeta sio"},
    {13, 38, "Energy Wave", "exevo mort hur"},
    {14, 27, "Chameleon", "adevo ina"},
    {15, 17, "Fireball", "adori flam"},
    {16, 23, "Great Fireball", "adori gran flam"},
    {17, 27, "Fire Bomb", "adevo mas flam"},
    {18, 31, "Explosion", "adevo mas hur"},
    {19, 18, "Fire Wave", "exevo flam hur"},
    {20,  8, "Find Person", "exiva"},
    {21, 45, "Sudden Death", "adori vita vis"},
    {22, 23, "Energy Beam", "exevo vis lux"},
    {23, 29, "Great Energy Beam", "exevo gran vis lux"},
    {24, 60, "Ultimate Explosion", "exevo gran mas vis"},
    {25, 15, "Fire Field", "adevo grav flam"},
    {26, 14, "Poison Field", "adevo grav pox"},
    {27, 18, "Energy Field", "adevo grav vis"},
    {28, 33, "Fire Wall", "adevo mas grav flam"},
    {29, 10, "Antidote", "exana pox"},
    {30, 17, "Destroy Field", "adito grav"},
    {31, 15, "Antidote Rune", "adana pox"},
    {32, 29, "Poison Wall", "adevo mas grav pox"},
    {33, 41, "Energy Wall", "adevo mas grav vis"},
    {38, 23, "Creature Illusion", "utevo res ina"},
    {39, 20, "Strong Haste", "utani gran hur"},
    {42, 14, "Food", "exevo pan"},
    {44, 14, "Magic Shield", "utamo vita"},
    {45, 35, "Invisible", "utana vid"},
    {48, 16, "Poisoned Arrow", "exevo con pox"},
    {49, 25, "Explosive Arrow", "exevo con flam"},
    {50, 27, "Soulfire", "adevo res flam"},
    {51, 13, "Conjure Arrow", "exevo con"},
    {54, 54, "Paralyze", "adana ani"},
    {55, 37, "Energy Bomb", "adevo mas vis"},
    {56, 50, "Poison Storm", "exevo gran mas pox"},
    {75, 26, "Ultimate Light", "utevo vis lux"},
    {76,  9, "Magic Rope", "exani tera"},
    {77, 21, "Envenom", "adevo res pox"},
    {78, 21, "Desintegrate", "adito tera"},
    {79, 17, "Conjure Bolt", "exevo con mort"},
    {80, 35, "Berserk", "exori"},
    {81, 12, "Levitate", "exani hur"},
    {82, 36, "Mass Healing", "exura gran mas res"},
    {83, 27, "Animate Dead", "adana mort"},
    {84, 18, "Heal Friend", "exura sio"},
    {85, 30, "Undead Legion", "exana mas mort"},
    {86, 32, "Magic Wall", "adevo grav tera"},
    {87, 11, "Force Strike", "exori mort"},
    {88, 12, "Energy Strike", "exori vis"},
    {89, 12, "Flame Strike", "exori flam"},
    {90, 26, "Cancel Invisibility", "exana ina"},
    {91, 25, "Poison Bomb", "adevo mas pox"},
    {92, 41, "Enchant Staff", "exeta vis"},
    {93, 20, "Challenge", "exeta res"},
    {94, 27, "Wild Growth", "exevo grav vita"},
    {95, 59, "Power Bolt", "exevo con vis"}
};

uint16_t npc_spell_min_level(uint16_t spell_id)
{
    for (unsigned i = 0; i < sizeof(g_npc_spells) / sizeof(g_npc_spells[0]); ++i) {
        if (g_npc_spells[i].id == spell_id) {
            return g_npc_spells[i].min_level;
        }
    }
    return 8;
}

const char* npc_spell_name(uint16_t spell_id)
{
    for (unsigned i = 0; i < sizeof(g_npc_spells) / sizeof(g_npc_spells[0]); ++i) {
        if (g_npc_spells[i].id == spell_id) {
            return g_npc_spells[i].name;
        }
    }
    return "";
}

const char* npc_spell_words(uint16_t spell_id)
{
    for (unsigned i = 0; i < sizeof(g_npc_spells) / sizeof(g_npc_spells[0]); ++i) {
        if (g_npc_spells[i].id == spell_id) {
            return g_npc_spells[i].words;
        }
    }
    return "";
}

static void strip_spaces(char* dst, size_t cap, const char* src)
{
    size_t d = 0;
    while (*src && d + 1 < cap) {
        if (!ascii_is_space(*src)) {
            dst[d++] = *src;
        }
        ++src;
    }
    dst[d] = 0;
}

static int match_rule(char* lhs, uint8_t situation,
                      const NpcReplyContext* context, const char* text,
                      uint32_t var_num, int has_var_num,
                      int* condition_count, int* short_circuit)
{
    char* cursor = lhs;
    const char* text_cursor = text;
    *condition_count = 0;
    *short_circuit = 0;
    while (*cursor) {
        char* condition = next_condition(&cursor);
        if (!condition[0]) {
            continue;
        }
        ++*condition_count;
        if (strcmp(condition, "!") == 0) {
            *short_circuit = 1;
            return 1;
        }

        if (condition[0] == '"') {
            if (!match_text_condition(condition, text, &text_cursor)) return 0;
            continue;
        }
        if (ascii_equal(condition, "ADDRESS")) {
            if (situation != NPC_SITUATION_ADDRESS) return 0;
            continue;
        }
        if (ascii_equal(condition, "BUSY")) {
            if (situation != NPC_SITUATION_BUSY) return 0;
            continue;
        }
        if (ascii_equal(condition, "VANISH")) {
            if (situation != NPC_SITUATION_VANISH) return 0;
            continue;
        }
        if (ascii_equal(condition, "male")) {
            if (context->sex != NPC_SEX_MALE) return 0;
            continue;
        }
        if (ascii_equal(condition, "female")) {
            if (context->sex != NPC_SEX_FEMALE) return 0;
            continue;
        }
        if (ascii_equal(condition, "premium")) {
            if (!context->premium) return 0;
            continue;
        }

        char clean[128];
        strip_spaces(clean, sizeof(clean), condition);

        if (ascii_equal(clean, "Knight")) {
            if (context->vocation != 1 && context->vocation != 5) return 0;
        } else if (ascii_equal(clean, "Paladin")) {
            if (context->vocation != 2 && context->vocation != 6) return 0;
        } else if (ascii_equal(clean, "Sorcerer")) {
            if (context->vocation != 3 && context->vocation != 7) return 0;
        } else if (ascii_equal(clean, "Druid")) {
            if (context->vocation != 4 && context->vocation != 8) return 0;
        } else if (ascii_equal(clean, "Promoted")) {
            if (context->vocation < 5 || context->vocation > 8) return 0;
        } else if (ascii_equal(clean, "!Promoted")) {
            if (context->vocation >= 5 && context->vocation <= 8) return 0;
        } else if (ascii_equal(clean, "Level<SpellLevel(Type)")) {
            uint16_t req = npc_spell_min_level(context->trade_type);
            if (context->level >= req) return 0;
        } else if (ascii_equal(clean, "Level>=SpellLevel(Type)")) {
            uint16_t req = npc_spell_min_level(context->trade_type);
            if (context->level < req) return 0;
        } else if (ascii_starts_with(clean, "SpellKnown(") && strchr(clean, ')')) {
            const char* close = strchr(clean, ')');
            uint16_t sp_id = 0;
            if (strncmp(clean + 11, "Type)", 5) == 0 || ascii_starts_with(clean + 11, "Type)")) {
                sp_id = context->trade_type;
            } else {
                sp_id = (uint16_t)strtoul(clean + 11, 0, 10);
            }
            int known = (context->spell_known_callback && sp_id > 0)
                ? context->spell_known_callback(context->user_data, sp_id) : 0;
            const char* eq = close + 1;
            if (*eq == '=') {
                int wanted = (int)strtol(eq + 1, 0, 10);
                if ((known != 0) != (wanted != 0)) return 0;
            } else if (!known) {
                return 0;
            }
        } else if (ascii_starts_with(condition, "level")) {
            if (!compare_level(condition, context->level)) return 0;
        } else if (ascii_equal(clean, "PZBlock")) {
            if (!context->pz_block) return 0;
        } else if (ascii_starts_with(clean, "HP<")) {
            char* end = 0;
            unsigned long h = strtoul(clean + 3, &end, 10);
            if (end == clean + 3 || context->hp >= (uint16_t)h) return 0;
        } else if (ascii_starts_with(clean, "HP>")) {
            char* end = 0;
            unsigned long h = strtoul(clean + 3, &end, 10);
            if (end == clean + 3 || context->hp <= (uint16_t)h) return 0;
        } else if (ascii_starts_with(clean, "Burning>")) {
            char* end = 0;
            unsigned long b = strtoul(clean + 8, &end, 10);
            if (end == clean + 8 || context->burning <= (uint8_t)b) return 0;
        } else if (ascii_starts_with(clean, "Poison>")) {
            char* end = 0;
            unsigned long p = strtoul(clean + 7, &end, 10);
            if (end == clean + 7 || context->poison <= (uint8_t)p) return 0;
        } else if (ascii_starts_with(clean, "Topic=")) {
            char* end = 0;
            unsigned long t = strtoul(clean + 6, &end, 10);
            if (end == clean + 6 || (uint8_t)t != context->topic) return 0;
        } else if (ascii_starts_with(clean, "Topic>")) {
            char* end = 0;
            unsigned long t = strtoul(clean + 6, &end, 10);
            if (end == clean + 6 || context->topic <= (uint8_t)t) return 0;
        } else if (ascii_starts_with(clean, "Topic<")) {
            char* end = 0;
            unsigned long t = strtoul(clean + 6, &end, 10);
            if (end == clean + 6 || context->topic >= (uint8_t)t) return 0;
        } else if (ascii_starts_with(clean, "Data=")) {
            char* end = 0;
            unsigned long d = strtoul(clean + 5, &end, 10);
            if (end == clean + 5 || (uint8_t)d != context->data) return 0;
        } else if (ascii_equal(clean, "CountMoney>=Price")) {
            if (context->player_money < context->trade_price) return 0;
        } else if (ascii_equal(clean, "CountMoney<Price")) {
            if (context->player_money >= context->trade_price) return 0;
        } else if (ascii_equal(clean, "CountMoney<=Price")) {
            if (context->player_money > context->trade_price) return 0;
        } else if (ascii_equal(clean, "CountMoney>Price")) {
            if (context->player_money <= context->trade_price) return 0;
        } else if (ascii_equal(clean, "CountMoney=Price")) {
            if (context->player_money != context->trade_price) return 0;
        } else if (ascii_equal(clean, "Count(Type)>=Amount")) {
            if (context->item_count < context->trade_amount) return 0;
        } else if (ascii_starts_with(clean, "Count(") && strchr(clean, ')')) {
            const char* close = strchr(clean, ')');
            char* end = 0;
            unsigned long item_id = strtoul(clean + 6, &end, 10);
            if (end != close) return 0;
            const char* op_ptr = close + 1;
            int op = 0;
            if (*op_ptr == '>' && op_ptr[1] == '=') { op = 1; op_ptr += 2; }
            else if (*op_ptr == '>') { op = 2; ++op_ptr; }
            else if (*op_ptr == '=') { op = 3; ++op_ptr; }
            else return 0;
            unsigned long req = strtoul(op_ptr, &end, 10);
            if (end == op_ptr) return 0;
            uint32_t actual = 0;
            if (context->count_item_callback) {
                actual = context->count_item_callback(context->user_data, (uint16_t)item_id);
            }
            if (op == 1 && actual < req) return 0;
            if (op == 2 && actual <= req) return 0;
            if (op == 3 && actual != req) return 0;
        } else if (ascii_starts_with(clean, "QuestValue(") && strchr(clean, ')')) {
            const char* close = strchr(clean, ')');
            char* end = 0;
            unsigned long qid = strtoul(clean + 11, &end, 10);
            if (end != close) return 0;
            const char* op_ptr = close + 1;
            while (*op_ptr == ' ') ++op_ptr;
            int op = 0;
            if (*op_ptr == '>' && op_ptr[1] == '=') { op = 1; op_ptr += 2; }
            else if (*op_ptr == '>') { op = 2; ++op_ptr; }
            else if (*op_ptr == '<' && op_ptr[1] == '=') { op = 3; op_ptr += 2; }
            else if (*op_ptr == '<') { op = 4; ++op_ptr; }
            else if (*op_ptr == '=') { op = 5; ++op_ptr; }
            else return 0;
            while (*op_ptr == ' ') ++op_ptr;
            unsigned long req = strtoul(op_ptr, &end, 10);
            if (end == op_ptr) return 0;
            uint32_t actual = 0;
            if (context->get_quest_callback) {
                actual = context->get_quest_callback(context->user_data, (uint16_t)qid);
            }
            if (op == 1 && actual < req) return 0;
            if (op == 2 && actual <= req) return 0;
            if (op == 3 && actual > req) return 0;
            if (op == 4 && actual >= req) return 0;
            if (op == 5 && actual != req) return 0;
        } else if (ascii_starts_with(clean, "Amount>")) {
            char* end = 0;
            unsigned long thresh = strtoul(clean + 7, &end, 10);
            if (end == clean + 7 || context->trade_amount <= thresh) return 0;
        } else if (strcmp(clean, "%1") == 0) {
            if (!has_var_num) return 0;
        } else if (strstr(clean, "<%1")) {
            char* end = 0;
            unsigned long thresh = strtoul(clean, &end, 10);
            if (end == clean || !has_var_num || thresh >= var_num) return 0;
        } else if (ascii_starts_with(clean, "%1<")) {
            char* end = 0;
            unsigned long thresh = strtoul(clean + 3, &end, 10);
            if (end == clean + 3 || !has_var_num || var_num >= thresh) return 0;
        } else if (ascii_starts_with(clean, "%1>")) {
            char* end = 0;
            unsigned long thresh = strtoul(clean + 3, &end, 10);
            if (end == clean + 3 || !has_var_num || var_num <= thresh) return 0;
        } else {
            return 0;
        }
    }
    return 1;
}

static int contains_identifier(const char* actions, const char* identifier)
{
    size_t length = strlen(identifier);
    int quoted = 0;
    for (const char* p = actions; *p; ++p) {
        if (*p == '"' && (p == actions || p[-1] != '\\')) {
            quoted = !quoted;
            continue;
        }
        if (!quoted && (p == actions || !ascii_is_word(p[-1]))) {
            size_t i = 0;
            while (i < length && p[i] &&
                   ascii_lower(p[i]) == ascii_lower(identifier[i])) ++i;
            if (i == length && !ascii_is_word(p[i])) return 1;
        }
    }
    return 0;
}

static int parse_rule_action(const char* rhs,
                             const NpcRuleAction* previous,
                             NpcRuleAction* action,
                             const NpcReplyContext* context,
                             uint32_t var_num,
                             int has_var_num)
{
    (void)has_var_num;
    const char* p = rhs;
    memset(action, 0, sizeof(*action));
    while (*p && ascii_is_space(*p)) ++p;
    if (*p == '*') {
        *action = *previous;
        return 1;
    }
    action->idle = contains_identifier(rhs, "Idle") ? 1 : 0;

    while (*p) {
        while (*p && (ascii_is_space(*p) || *p == ',')) ++p;
        if (!*p) break;
        if (*p == '"') {
            ++p;
            unsigned length = 0;
            while (*p && *p != '"') {
                char c = *p++;
                if (c == '\\' && *p) c = *p++;
                if (length + 1 >= sizeof(action->response)) return 0;
                action->response[length++] = c;
            }
            if (*p != '"') return 0;
            ++p;
            action->response[length] = 0;
            action->has_response = 1;
            continue;
        }

        char token[128];
        unsigned tlen = 0;
        int paren_depth = 0;
        while (*p && (*p != ',' || paren_depth > 0)) {
            if (*p == '(') ++paren_depth;
            else if (*p == ')' && paren_depth > 0) --paren_depth;
            if (!ascii_is_space(*p) && tlen + 1 < sizeof(token)) {
                token[tlen++] = *p;
            }
            ++p;
        }
        token[tlen] = 0;

        if (ascii_starts_with(token, "Topic=")) {
            action->set_topic = 1;
            action->topic = (uint8_t)strtoul(token + 6, 0, 10);
        } else if (ascii_starts_with(token, "Type=")) {
            action->set_type = 1;
            action->trade_type = (uint16_t)strtoul(token + 5, 0, 10);
        } else if (ascii_starts_with(token, "Amount=")) {
            action->set_amount = 1;
            if (strcmp(token + 7, "%1") == 0) {
                action->trade_amount = var_num;
            } else if (ascii_starts_with(token + 7, "%1*")) {
                unsigned long mult = strtoul(token + 10, 0, 10);
                action->trade_amount = var_num * (uint32_t)mult;
            } else if (ascii_equal(token + 7, "SpellLevel(Type)")) {
                uint16_t st = action->set_type ? action->trade_type
                    : (context ? context->trade_type : 0);
                action->trade_amount = npc_spell_min_level(st);
            } else if (ascii_starts_with(token + 7, "Count(") && strchr(token + 7, ')')) {
                unsigned long item_id = strtoul(token + 13, 0, 10);
                uint32_t cnt = context && context->count_item_callback
                    ? context->count_item_callback(context->user_data, (uint16_t)item_id) : 0;
                action->trade_amount = cnt;
            } else {
                action->trade_amount = (uint32_t)strtoul(token + 7, 0, 10);
            }
        } else if (ascii_starts_with(token, "Price=")) {
            action->set_price = 1;
            if (ascii_starts_with(token + 6, "Amount*")) {
                unsigned long mult = strtoul(token + 13, 0, 10);
                uint32_t amt = action->set_amount ? action->trade_amount : (context ? context->trade_amount : 0);
                action->trade_price = amt * (uint32_t)mult;
            } else if (strstr(token + 6, "*%1")) {
                unsigned long mult = strtoul(token + 6, 0, 10);
                action->trade_price = (uint32_t)mult * var_num;
            } else {
                action->trade_price = (uint32_t)strtoul(token + 6, 0, 10);
            }
        } else if (ascii_equal(token, "DeleteMoney")) {
            action->action_flags |= NPC_ACTION_DELETE_MONEY;
        } else if (ascii_equal(token, "CreateMoney")) {
            action->action_flags |= NPC_ACTION_CREATE_MONEY;
        } else if (ascii_starts_with(token, "Create(")) {
            action->action_flags |= NPC_ACTION_CREATE_ITEM;
            if (ascii_equal(token, "Create(Type)")) {
                action->create_type = action->set_type ? action->trade_type
                    : (context ? context->trade_type : 0);
            } else {
                action->create_type = (uint16_t)strtoul(token + 7, 0, 10);
            }
        } else if (ascii_starts_with(token, "Delete(")) {
            action->action_flags |= NPC_ACTION_DELETE_ITEM;
            if (ascii_equal(token, "Delete(Type)")) {
                action->delete_type = action->set_type ? action->trade_type
                    : (context ? context->trade_type : 0);
            } else {
                action->delete_type = (uint16_t)strtoul(token + 7, 0, 10);
            }
        } else if (ascii_starts_with(token, "Data=")) {
            action->set_data = 1;
            action->data = (uint8_t)strtoul(token + 5, 0, 10);
        } else if (ascii_starts_with(token, "Profession(")) {
            action->action_flags |= NPC_ACTION_PROFESSION;
            if (ascii_equal(token, "Profession(Type)")) {
                action->profession = action->set_type ? action->trade_type
                    : (context ? context->trade_type : 0);
            } else {
                action->profession = (uint16_t)strtoul(token + 11, 0, 10);
            }
        } else if (ascii_starts_with(token, "TeachSpell(")) {
            action->action_flags |= NPC_ACTION_TEACH_SPELL;
            if (ascii_equal(token, "TeachSpell(Type)")) {
                action->spell_id = action->set_type ? action->trade_type
                    : (context ? context->trade_type : 0);
            } else {
                action->spell_id = (uint16_t)strtoul(token + 11, 0, 10);
            }
        } else if (ascii_starts_with(token, "StartPosition(")) {
            action->action_flags |= NPC_ACTION_START_POS;
            unsigned int sx = 0, sy = 0, sz = 0;
            if (sscanf(token + 14, "%u,%u,%u", &sx, &sy, &sz) >= 3) {
                action->start_x = (uint16_t)sx;
                action->start_y = (uint16_t)sy;
                action->start_z = (uint8_t)sz;
            }
        } else if (ascii_starts_with(token, "Teleport(")) {
            action->action_flags |= NPC_ACTION_TELEPORT;
            unsigned int tx = 0, ty = 0, tz = 0;
            if (sscanf(token + 9, "%u,%u,%u", &tx, &ty, &tz) >= 3) {
                action->teleport_x = (uint16_t)tx;
                action->teleport_y = (uint16_t)ty;
                action->teleport_z = (uint8_t)tz;
            }
        } else if (ascii_starts_with(token, "EffectOpp(")) {
            action->action_flags |= NPC_ACTION_EFFECT_OPP;
            action->effect_opp = (uint8_t)strtoul(token + 10, 0, 10);
        } else if (ascii_starts_with(token, "SetQuestValue(")) {
            action->action_flags |= NPC_ACTION_SET_QUEST;
            unsigned int qid = 0, qval = 0;
            if (sscanf(token + 14, "%u,%u", &qid, &qval) >= 2) {
                action->quest_id = (uint16_t)qid;
                action->quest_value = (uint8_t)qval;
            }
        } else if (ascii_starts_with(token, "HP=")) {
            action->action_flags |= NPC_ACTION_SET_HP;
            action->target_hp = (uint16_t)strtoul(token + 3, 0, 10);
        } else if (ascii_starts_with(token, "Burning(")) {
            action->action_flags |= NPC_ACTION_CURE_BURNING;
        } else if (ascii_starts_with(token, "Poison(")) {
            action->action_flags |= NPC_ACTION_CURE_POISON;
        }
    }
    return 1;
}

static int append_text(char* out, unsigned capacity, unsigned* used,
                       const char* text)
{
    size_t length = strlen(text);
    if (*used + length >= capacity) return 0;
    memcpy(out + *used, text, length);
    *used += (unsigned)length;
    out[*used] = 0;
    return 1;
}

static int format_response(char* out, unsigned capacity, const char* source,
                           const NpcReplyContext* context,
                           const NpcRuleAction* action)
{
    unsigned used = 0;
    out[0] = 0;
    for (const char* p = source; *p; ++p) {
        if (*p == '%' && p[1] == 'N') {
            if (!append_text(out, capacity, &used,
                             context->player_name ? context->player_name : "")) {
                return 0;
            }
            ++p;
        } else if (*p == '%' && p[1] == 'T') {
            char clock_text[16] = "00:00";
            time_t now = time(0);
            struct tm* local = localtime(&now);
            if (local) {
                snprintf(clock_text, sizeof(clock_text), "%02d:%02d",
                         local->tm_hour, local->tm_min);
            }
            if (!append_text(out, capacity, &used, clock_text)) return 0;
            ++p;
        } else if (*p == '%' && p[1] == 'P') {
            uint32_t price = action && action->set_price ? action->trade_price
                : (context ? context->trade_price : 0);
            char num_buf[16];
            snprintf(num_buf, sizeof(num_buf), "%u", (unsigned)price);
            if (!append_text(out, capacity, &used, num_buf)) return 0;
            ++p;
        } else if (*p == '%' && p[1] == 'A') {
            uint32_t amount = action && action->set_amount ? action->trade_amount
                : (context ? context->trade_amount : 0);
            char num_buf[16];
            snprintf(num_buf, sizeof(num_buf), "%u", (unsigned)amount);
            if (!append_text(out, capacity, &used, num_buf)) return 0;
            ++p;
        } else {
            char character[2];
            character[0] = *p;
            character[1] = 0;
            if (!append_text(out, capacity, &used, character)) return 0;
        }
    }
    return 1;
}

int npc_catalog_reply(const NpcDefinition* definition,
                      uint8_t situation,
                      const NpcReplyContext* context,
                      const char* text,
                      char* response,
                      unsigned response_capacity,
                      int* idle,
                      NpcReplyResult* result)
{
    char path[NPC_PATH_CAPACITY];
    char line[NPC_LINE_CAPACITY];
    NpcRuleAction previous;
    NpcRuleAction best;
    int best_conditions = -1;
    int matched = 0;
    FILE* file;
    uint32_t var_num = 0;
    int has_var_num = extract_first_number(text, &var_num);

    if (response && response_capacity) response[0] = 0;
    if (idle) *idle = 0;
    if (result) memset(result, 0, sizeof(*result));
    if (!g_ready || !definition || !context || !text || !response ||
        response_capacity == 0 || !idle || situation > NPC_SITUATION_VANISH) {
        set_error("invalid NPC reply request");
        return 0;
    }
    memset(&previous, 0, sizeof(previous));
    memset(&best, 0, sizeof(best));

    if (definition->script_cached) {
        /* Precompute bitmask of ASCII letters that begin a word in `text`.
         * Any rule starting with a quoted literal whose first letter is not
         * in this mask cannot match left-to-right in match_rule(). */
        uint32_t text_wstart_mask = 0u;
        for (const char* tp = text; *tp; ++tp) {
            if (tp == text || !ascii_is_word(tp[-1])) {
                char lc = ascii_lower(*tp);
                if (lc >= 'a' && lc <= 'z') {
                    text_wstart_mask |= (1u << (unsigned)(lc - 'a'));
                }
            }
        }
        const char* cursor = g_script_pool + definition->script_offset;
        const char* end = cursor + definition->script_length;
        const char* prev_rhs = 0;
        const char* best_rhs = 0;
        while (cursor < end) {
            const char* rule_start = cursor;
            const char* arrow = find_arrow(rule_start);
            if (!arrow) {
                cursor += strlen(rule_start) + 1;
                continue;
            }
            const char* rhs_ptr = arrow + 2;
            while (*rhs_ptr && ascii_is_space(*rhs_ptr)) {
                ++rhs_ptr;
            }
            cursor = rhs_ptr + strlen(rhs_ptr) + 1;
            const char* effective_rhs = rhs_ptr;
            if (*rhs_ptr == '*') {
                effective_rhs = prev_rhs;
            } else {
                prev_rhs = rhs_ptr;
            }

            const char* lp = rule_start;
            while (lp < arrow && ascii_is_space(*lp)) {
                ++lp;
            }
            if (lp < arrow) {
                if (lp[0] == '"') {
                    if (lp + 1 < arrow) {
                        char fc = ascii_lower(lp[1]);
                        if (fc >= 'a' && fc <= 'z' &&
                            !(text_wstart_mask & (1u << (unsigned)(fc - 'a')))) {
                            continue;
                        }
                    }
                } else if (situation != NPC_SITUATION_ADDRESS &&
                           (size_t)(arrow - lp) >= 7u &&
                           lp[0] == 'A' && memcmp(lp, "ADDRESS", 7u) == 0 &&
                           (lp + 7 == arrow || lp[7] == ',' || ascii_is_space(lp[7]))) {
                    continue;
                } else if (situation != NPC_SITUATION_BUSY &&
                           (size_t)(arrow - lp) >= 4u &&
                           lp[0] == 'B' && memcmp(lp, "BUSY", 4u) == 0 &&
                           (lp + 4 == arrow || lp[4] == ',' || ascii_is_space(lp[4]))) {
                    continue;
                } else if (situation != NPC_SITUATION_VANISH &&
                           (size_t)(arrow - lp) >= 6u &&
                           lp[0] == 'V' && memcmp(lp, "VANISH", 6u) == 0 &&
                           (lp + 6 == arrow || lp[6] == ',' || ascii_is_space(lp[6]))) {
                    continue;
                }
            }

            size_t lhs_len = (size_t)(arrow - lp);
            if (lhs_len >= sizeof(line)) {
                lhs_len = sizeof(line) - 1;
            }
            memcpy(line, lp, lhs_len);
            line[lhs_len] = 0;
            char* lhs = trim(line);

            int conditions = 0;
            int short_circuit = 0;
            if (match_rule(lhs, situation, context, text, var_num, has_var_num,
                           &conditions, &short_circuit) &&
                (short_circuit || conditions > best_conditions)) {
                best_rhs = effective_rhs;
                best_conditions = conditions;
                matched = 1;
                if (short_circuit) break;
            }
        }
        if (matched) {
            if (best_rhs) {
                if (!parse_rule_action(best_rhs, &previous, &best, context, var_num, has_var_num)) {
                    set_error("invalid or overlong NPC action in %s",
                              definition->file_name);
                    return 0;
                }
            } else {
                memset(&best, 0, sizeof(best));
            }
        }
    } else {
        if (!join_path(path, sizeof(path), g_npc_dir, definition->file_name)) {
            set_error("NPC definition path is too long");
            return 0;
        }
        file = fopen(path, "rb");
        if (!file) {
            set_error("cannot open NPC definition: %s", path);
            return 0;
        }
        while (fgets(line, sizeof(line), file)) {
            char* content = trim(line);
            if (content[0] == '@' && content[1] == '"') {
                char ndb_name[NPC_CATALOG_FILE_CAPACITY];
                char ndb_path[NPC_PATH_CAPACITY];
                if (parse_quoted(content + 1, ndb_name, sizeof(ndb_name)) &&
                    join_path(ndb_path, sizeof(ndb_path), g_npc_dir, ndb_name)) {
                    FILE* nf = fopen(ndb_path, "rb");
                    if (nf) {
                        int stop_early = 0;
                        while (fgets(line, sizeof(line), nf)) {
                            char* ncontent = trim(line);
                            const char* arrow = find_arrow(ncontent);
                            NpcRuleAction action;
                            if (!arrow) continue;
                            char* mutable_arrow = (char*)arrow;
                            *mutable_arrow = 0;
                            char* lhs = trim(ncontent);
                            const char* rhs = trim(mutable_arrow + 2);
                            if (!parse_rule_action(rhs, &previous, &action, context, var_num, has_var_num)) {
                                continue;
                            }
                            previous = action;
                            int conditions = 0;
                            int short_circuit = 0;
                            if (match_rule(lhs, situation, context, text, var_num, has_var_num,
                                           &conditions, &short_circuit) &&
                                (short_circuit || conditions > best_conditions)) {
                                best = action;
                                best_conditions = conditions;
                                matched = 1;
                                if (short_circuit) { stop_early = 1; break; }
                            }
                        }
                        fclose(nf);
                        if (stop_early) break;
                    }
                }
                continue;
            }
            const char* arrow = find_arrow(content);
            NpcRuleAction action;
            if (!arrow) continue;
            char* mutable_arrow = (char*)arrow;
            *mutable_arrow = 0;
            char* lhs = trim(content);
            const char* rhs = trim(mutable_arrow + 2);
            if (!parse_rule_action(rhs, &previous, &action, context, var_num, has_var_num)) {
                fclose(file);
                set_error("invalid or overlong NPC action in %s",
                          definition->file_name);
                return 0;
            }
            previous = action;

            int conditions = 0;
            int short_circuit = 0;
            if (match_rule(lhs, situation, context, text, var_num, has_var_num,
                           &conditions, &short_circuit) &&
                (short_circuit || conditions > best_conditions)) {
                best = action;
                best_conditions = conditions;
                matched = 1;
                if (short_circuit) break;
            }
        }
        if (ferror(file)) {
            fclose(file);
            set_error("cannot read NPC definition: %s", path);
            return 0;
        }
        fclose(file);
    }
    clear_error();
    if (!matched) return 0;
    *idle = best.idle;
    if (best.has_response &&
        !format_response(response, response_capacity, best.response, context, &best)) {
        set_error("formatted NPC response is too long: %s", definition->name);
        response[0] = 0;
        return 0;
    }
    if (result) {
        result->topic = best.topic;
        result->set_topic = best.set_topic;
        result->data = best.data;
        result->set_data = best.set_data;
        result->trade_type = best.trade_type;
        result->set_type = best.set_type;
        result->trade_amount = best.trade_amount;
        result->set_amount = best.set_amount;
        result->trade_price = best.trade_price;
        result->set_price = best.set_price;
        result->action_flags = best.action_flags;
        result->create_type = best.create_type;
        result->delete_type = best.delete_type;
        result->profession = best.profession;
        result->start_x = best.start_x;
        result->start_y = best.start_y;
        result->start_z = best.start_z;
        result->teleport_x = best.teleport_x;
        result->teleport_y = best.teleport_y;
        result->teleport_z = best.teleport_z;
        result->effect_opp = best.effect_opp;
        result->quest_id = best.quest_id;
        result->quest_value = best.quest_value;
        result->spell_id = best.spell_id;
        result->target_hp = best.target_hp;
    }
    return 1;
}

const char* npc_catalog_last_error(void)
{
    return g_last_error;
}
