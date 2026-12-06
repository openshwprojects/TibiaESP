/*
 * monster_catalog.cpp - see monster_catalog.h
 */
#include "monster_catalog.h"
#include "config.h"

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#endif

#define MONSTER_PATH_CAPACITY       512
#define MONSTER_FILE_NAME_CAPACITY   64
#define MONSTER_FILE_CAPACITY     16384
#define MONSTER_TOKEN_CAPACITY       64
#define MONSTER_ERROR_CAPACITY      256

enum MonsterTokenType {
    MONSTER_TOKEN_END,
    MONSTER_TOKEN_IDENTIFIER,
    MONSTER_TOKEN_NUMBER,
    MONSTER_TOKEN_STRING,
    MONSTER_TOKEN_SYMBOL,
    MONSTER_TOKEN_INVALID
};

struct MonsterToken {
    int type;
    long number;
    char symbol;
    char text[MONSTER_TOKEN_CAPACITY];
};

struct MonsterLexer {
    const char* cursor;
    const char* end;
    int line;
};

struct MonsterParser {
    MonsterLexer lexer;
    MonsterToken token;
    const char* file_name;
    int failed;
};

struct MonsterIndexEntry {
    char file_name[MONSTER_FILE_NAME_CAPACITY];
    char lookup_name[MONSTER_CATALOG_NAME_CAPACITY];
    char file_stem[MONSTER_CATALOG_NAME_CAPACITY];
    uint16_t race_number;
    uint8_t loaded;
};

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
static MonsterIndexEntry* g_index = NULL;
static MonsterDefinition* g_definitions = NULL;
static MonsterHomeDefinition* g_homes = NULL;
static char* g_file_buffer = NULL;
#else
static MonsterIndexEntry g_index[MONSTER_CATALOG_MAX_MONSTERS];
static MonsterDefinition g_definitions[MONSTER_CATALOG_MAX_MONSTERS];
static MonsterHomeDefinition g_homes[MONSTER_HOME_CATALOG_MAX_HOMES];
static char g_file_buffer[MONSTER_FILE_CAPACITY];
#endif
static MonsterDefinition g_fallback;
static char g_monster_dir[MONSTER_PATH_CAPACITY];
static char g_last_error[MONSTER_ERROR_CAPACITY];
static unsigned g_index_count;
static unsigned g_loaded_count;
static unsigned g_home_count;
static int g_ready;
static int g_home_ready;
const MonsterHomeDefinition* g_monster_homes_pub = 0;
unsigned g_monster_home_count_pub = 0u;
static int g_fallback_ready;
static int16_t g_race_to_index[512];
static uint16_t g_race_hunt_levels[512];

static char ascii_lower(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static int ascii_is_alpha(char c)
{
    c = ascii_lower(c);
    return c >= 'a' && c <= 'z';
}

static int ascii_is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int ascii_is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int copy_text(char* out, unsigned outcap, const char* text)
{
    size_t length;
    if (!out || outcap == 0 || !text) {
        return 0;
    }
    length = strlen(text);
    if (length >= outcap) {
        return 0;
    }
    memcpy(out, text, length + 1);
    return 1;
}

static int normalize_name(char* out, unsigned outcap, const char* name)
{
    const char* begin;
    const char* end;
    unsigned length;
    if (!out || outcap == 0 || !name) {
        return 0;
    }
    begin = name;
    while (*begin && ascii_is_space(*begin)) {
        ++begin;
    }
    end = begin + strlen(begin);
    while (end > begin && ascii_is_space(end[-1])) {
        --end;
    }
    length = (unsigned)(end - begin);
    if (length == 0 || length >= outcap) {
        return 0;
    }
    for (unsigned i = 0; i < length; ++i) {
        out[i] = ascii_lower(begin[i]);
    }
    out[length] = 0;
    return 1;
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

static int join_path(char* out, unsigned outcap,
                     const char* left, const char* right)
{
    size_t length;
    int needs_separator;
    int written;
    if (!out || outcap == 0 || !left || !left[0] || !right || !right[0]) {
        return 0;
    }
    length = strlen(left);
    needs_separator = left[length - 1] != '/' && left[length - 1] != '\\';
    written = snprintf(out, outcap, needs_separator ? "%s/%s" : "%s%s",
                       left, right);
    return written > 0 && written < (int)outcap;
}

static int has_mon_extension(const char* file_name)
{
    size_t length = file_name ? strlen(file_name) : 0;
    return length > 4 && file_name[length - 4] == '.' &&
           ascii_lower(file_name[length - 3]) == 'm' &&
           ascii_lower(file_name[length - 2]) == 'o' &&
           ascii_lower(file_name[length - 1]) == 'n';
}

static int read_index_metadata(const char* file_name, uint16_t* race_number,
                               char* lookup_name, unsigned name_capacity)
{
    char path[MONSTER_PATH_CAPACITY];
    char line[256];
    long race = -1;
    int got_name = 0;
    int first_property = 1;
    FILE* file;

    if (!join_path(path, sizeof(path), g_monster_dir, file_name)) {
        set_error("monster path is too long: %s", file_name);
        return 0;
    }
    file = fopen(path, "rb");
    if (!file) {
        set_error("cannot open monster definition: %s", path);
        return 0;
    }

    while ((!got_name || race < 0) && fgets(line, sizeof(line), file)) {
        char identifier[32];
        char* p = line;
        char* equal;
        unsigned identifier_length = 0;
        while (*p == ' ' || *p == '\t') {
            ++p;
        }
        if (!*p || *p == '#' || *p == '\r' || *p == '\n') {
            continue;
        }
        equal = strchr(p, '=');
        if (!equal) {
            fclose(file);
            set_error("invalid monster header in %s", file_name);
            return 0;
        }
        while (p < equal && (*p == ' ' || *p == '\t')) {
            ++p;
        }
        while (p < equal && !ascii_is_space(*p)) {
            if (identifier_length + 1 >= sizeof(identifier)) {
                fclose(file);
                set_error("monster header identifier is too long in %s", file_name);
                return 0;
            }
            identifier[identifier_length++] = ascii_lower(*p++);
        }
        identifier[identifier_length] = 0;
        if (first_property) {
            if (strcmp(identifier, "racenumber") != 0) {
                fclose(file);
                set_error("RaceNumber must be first in %s", file_name);
                return 0;
            }
            first_property = 0;
        }
        p = equal + 1;
        while (*p == ' ' || *p == '\t') {
            ++p;
        }
        if (strcmp(identifier, "racenumber") == 0) {
            char* number_end;
            errno = 0;
            race = strtol(p, &number_end, 10);
            if (errno || number_end == p || race < 1 || race >= 512) {
                fclose(file);
                set_error("invalid RaceNumber in %s", file_name);
                return 0;
            }
        } else if (strcmp(identifier, "name") == 0) {
            char raw_name[MONSTER_CATALOG_NAME_CAPACITY];
            unsigned length = 0;
            if (*p++ != '"') {
                fclose(file);
                set_error("invalid Name in %s", file_name);
                return 0;
            }
            while (*p && *p != '"' && *p != '\r' && *p != '\n') {
                if (length + 1 >= sizeof(raw_name)) {
                    fclose(file);
                    set_error("monster Name is too long in %s", file_name);
                    return 0;
                }
                raw_name[length++] = *p++;
            }
            if (*p != '"') {
                fclose(file);
                set_error("unterminated Name in %s", file_name);
                return 0;
            }
            raw_name[length] = 0;
            if (!normalize_name(lookup_name, name_capacity, raw_name)) {
                fclose(file);
                set_error("empty monster Name in %s", file_name);
                return 0;
            }
            got_name = 1;
        }
    }
    if (ferror(file)) {
        fclose(file);
        set_error("cannot read monster definition: %s", path);
        return 0;
    }
    fclose(file);
    if (race < 0 || !got_name) {
        set_error("incomplete monster header in %s", file_name);
        return 0;
    }
    *race_number = (uint16_t)race;
    return 1;
}

static int add_index_entry(const char* file_name)
{
    MonsterIndexEntry entry;
    const char* dot;
    unsigned stem_length;
    if (g_index_count >= MONSTER_CATALOG_MAX_MONSTERS) {
        set_error("too many monster definitions (maximum %d)",
                  MONSTER_CATALOG_MAX_MONSTERS);
        return 0;
    }
    memset(&entry, 0, sizeof(entry));
    if (!copy_text(entry.file_name, sizeof(entry.file_name), file_name) ||
        !read_index_metadata(file_name, &entry.race_number,
                             entry.lookup_name, sizeof(entry.lookup_name))) {
        if (!g_last_error[0]) {
            set_error("monster file name is too long: %s", file_name);
        }
        return 0;
    }
    dot = strrchr(file_name, '.');
    stem_length = dot ? (unsigned)(dot - file_name) : (unsigned)strlen(file_name);
    if (stem_length == 0 || stem_length >= sizeof(entry.file_stem)) {
        set_error("monster file stem is too long: %s", file_name);
        return 0;
    }
    for (unsigned i = 0; i < stem_length; ++i) {
        entry.file_stem[i] = ascii_lower(file_name[i]);
    }
    entry.file_stem[stem_length] = 0;

    for (unsigned i = 0; i < g_index_count; ++i) {
        if (g_index[i].race_number == entry.race_number) {
            set_error("duplicate monster RaceNumber %u", entry.race_number);
            return 0;
        }
        if (strcmp(g_index[i].file_stem, entry.file_stem) == 0) {
            set_error("duplicate monster file stem: %s", entry.file_stem);
            return 0;
        }
    }
    g_index[g_index_count++] = entry;
    return 1;
}

static void sort_index(void)
{
    for (unsigned i = 1; i < g_index_count; ++i) {
        MonsterIndexEntry value = g_index[i];
        unsigned j = i;
        while (j > 0 && g_index[j - 1].race_number > value.race_number) {
            g_index[j] = g_index[j - 1];
            --j;
        }
        g_index[j] = value;
    }
}

static uint16_t monster_hunt_level(const char* file_stem);
static const MonsterDefinition* load_entry(unsigned index);

static void rebuild_race_luts(void)
{
    for (unsigned i = 0; i < 512; ++i) {
        g_race_to_index[i] = -1;
        g_race_hunt_levels[i] = 65535u;
    }
    for (unsigned i = 0; i < g_index_count; ++i) {
        uint16_t r = g_index[i].race_number;
        if (r < 512u) {
            g_race_to_index[r] = (int16_t)i;
            g_race_hunt_levels[r] = monster_hunt_level(g_index[i].file_stem);
        }
    }
}

static int find_index_by_race(uint16_t race_number)
{
    if (race_number < 512u) {
        return (int)g_race_to_index[race_number];
    }
    return -1;
}

static void invalidate_catalog(void)
{
#if defined(ESP_PLATFORM)
    if (!g_index) {
        g_index = (MonsterIndexEntry*)heap_caps_calloc(
            MONSTER_CATALOG_MAX_MONSTERS, sizeof(MonsterIndexEntry),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!g_index) {
            g_index = (MonsterIndexEntry*)calloc(
                MONSTER_CATALOG_MAX_MONSTERS, sizeof(MonsterIndexEntry));
        }
    }
    if (!g_definitions) {
        g_definitions = (MonsterDefinition*)heap_caps_calloc(
            MONSTER_CATALOG_MAX_MONSTERS, sizeof(MonsterDefinition),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!g_definitions) {
            g_definitions = (MonsterDefinition*)calloc(
                MONSTER_CATALOG_MAX_MONSTERS, sizeof(MonsterDefinition));
        }
    }
    if (!g_file_buffer) {
        g_file_buffer = (char*)heap_caps_calloc(
            MONSTER_FILE_CAPACITY, 1,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!g_file_buffer) {
            g_file_buffer = (char*)calloc(MONSTER_FILE_CAPACITY, 1);
        }
    }
#endif
#if defined(ESP_PLATFORM)
    if (g_index)
#endif
    {
        memset(g_index, 0, sizeof(MonsterIndexEntry) * MONSTER_CATALOG_MAX_MONSTERS);
    }
#if defined(ESP_PLATFORM)
    if (g_definitions)
#endif
    {
        memset(g_definitions, 0, sizeof(MonsterDefinition) * MONSTER_CATALOG_MAX_MONSTERS);
    }
    g_monster_dir[0] = 0;
    g_index_count = 0;
    g_loaded_count = 0;
    g_ready = 0;
    for (unsigned i = 0; i < 512; ++i) {
        g_race_to_index[i] = -1;
        g_race_hunt_levels[i] = 65535u;
    }
}

static void invalidate_home_catalog(void)
{
#if defined(ESP_PLATFORM)
    if (!g_homes) {
        g_homes = (MonsterHomeDefinition*)heap_caps_calloc(
            MONSTER_HOME_CATALOG_MAX_HOMES, sizeof(MonsterHomeDefinition),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!g_homes) {
            g_homes = (MonsterHomeDefinition*)calloc(
                MONSTER_HOME_CATALOG_MAX_HOMES, sizeof(MonsterHomeDefinition));
        }
    }
    if (g_homes)
#endif
    {
        memset(g_homes, 0, sizeof(MonsterHomeDefinition) * MONSTER_HOME_CATALOG_MAX_HOMES);
    }
    g_home_count = 0;
    g_home_ready = 0;
    g_monster_homes_pub = 0;
    g_monster_home_count_pub = 0u;
}

#if !defined(ESP_PLATFORM)
static uint64_t mon_compute_dir_fingerprint(const char* mon_dir)
{
    uint64_t xsum = (static_cast<uint64_t>(0x9E3779B9u) << 32) | 0x7F4A7C15u;
    uint64_t asum = (static_cast<uint64_t>(0xCBF29CE4u) << 32) | 0x84222325u;
    const uint64_t fnv_prime = (static_cast<uint64_t>(0x00000100u) << 32) | 0x000001B3u;
    uint32_t fcount = 0u;
#ifdef _WIN32
    char pattern[MONSTER_PATH_CAPACITY];
    if (!join_path(pattern, sizeof(pattern), mon_dir, "*.mon")) {
        return 0u;
    }
    WIN32_FIND_DATAA data;
    HANDLE find = FindFirstFileExA(pattern, FindExInfoBasic, &data,
                                   FindExSearchNameMatch, 0,
                                   FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE) {
        return 0u;
    }
    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            !has_mon_extension(data.cFileName)) {
            continue;
        }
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
#else
    (void)mon_dir;
    (void)fnv_prime;
    return 0u;
#endif
    if (fcount == 0u) return 0u;
    uint64_t fp = (xsum ^ (asum * fnv_prime)) ^ ((uint64_t)fcount << 32) ^ (uint64_t)fcount;
    return fp ? fp : 1u;
}

static uint64_t mon_compute_homes_fingerprint(const char* db_path)
{
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA attr;
    if (!GetFileAttributesExA(db_path, GetFileExInfoStandard, &attr)) {
        return 0u;
    }
    const uint64_t prime = (static_cast<uint64_t>(0x00000100u) << 32) | 0x000001B3u;
    uint64_t h = (static_cast<uint64_t>(0xCBF29CE4u) << 32) | 0x84222325u;
    h = (h ^ (uint64_t)attr.nFileSizeLow) * prime;
    h = (h ^ (uint64_t)attr.nFileSizeHigh) * prime;
    h = (h ^ (uint64_t)attr.ftLastWriteTime.dwLowDateTime) * prime;
    h = (h ^ (uint64_t)attr.ftLastWriteTime.dwHighDateTime) * prime;
    h = (h ^ (uint64_t)g_index_count) * prime;
    for (unsigned i = 0; i < g_index_count; ++i) {
        h = (h ^ (uint64_t)g_index[i].race_number) * prime;
    }
    return h ? h : 1u;
#else
    (void)db_path;
    return 0u;
#endif
}
#endif

int monster_catalog_init(const char* map_root)
{
    invalidate_catalog();
    invalidate_home_catalog();
    clear_error();
    if (!map_root || !map_root[0] ||
        !join_path(g_monster_dir, sizeof(g_monster_dir), map_root, "mon")) {
        set_error("invalid monster catalogue root");
        return 0;
    }

#if defined(ESP_PLATFORM)
    char cache_path[MONSTER_PATH_CAPACITY];
    if (join_path(cache_path, sizeof(cache_path), map_root, "mon_idx.bin")) {
        FILE* cf = fopen(cache_path, "rb");
        if (cf) {
            char magic[8];
            uint32_t count = 0;
            if (fread(magic, 1, 8, cf) == 8 && memcmp(magic, "MONIDX01", 8) == 0 &&
                fread(&count, sizeof(uint32_t), 1, cf) == 1 &&
                count > 0 && count <= MONSTER_CATALOG_MAX_MONSTERS &&
                fread(g_index, sizeof(MonsterIndexEntry), count, cf) == count) {
                fclose(cf);
                for (uint32_t i = 0; i < count; ++i) {
                    g_index[i].loaded = 0;
                }
                g_index_count = count;
                rebuild_race_luts();
                g_ready = 1;
                clear_error();
                return 1;
            }
            fclose(cf);
        }
    }
#else
    char pc_cache_path[MONSTER_PATH_CAPACITY];
    pc_cache_path[0] = '\0';
    uint64_t pc_dir_fp = mon_compute_dir_fingerprint(g_monster_dir);
    if (pc_dir_fp != 0u &&
        join_path(pc_cache_path, sizeof(pc_cache_path), map_root, "mon_defs_pc.bin")) {
        FILE* cf = fopen(pc_cache_path, "rb");
        if (cf) {
            char magic[8];
            uint64_t cached_fp = 0u;
            uint32_t rec_sz = 0u, def_sz = 0u, count = 0u;
            if (fread(magic, 1, 8, cf) == 8 && memcmp(magic, "MONIDX03", 8) == 0 &&
                fread(&cached_fp, sizeof(uint64_t), 1, cf) == 1 && cached_fp == pc_dir_fp &&
                fread(&rec_sz, sizeof(uint32_t), 1, cf) == 1 && rec_sz == (uint32_t)sizeof(MonsterIndexEntry) &&
                fread(&def_sz, sizeof(uint32_t), 1, cf) == 1 && def_sz == (uint32_t)sizeof(MonsterDefinition) &&
                fread(&count, sizeof(uint32_t), 1, cf) == 1 &&
                count > 0 && count <= MONSTER_CATALOG_MAX_MONSTERS &&
                fread(g_index, sizeof(MonsterIndexEntry), count, cf) == count &&
                fread(g_definitions, sizeof(MonsterDefinition), count, cf) == count) {
                fclose(cf);
                g_index_count = count;
                g_loaded_count = 0;
                for (uint32_t i = 0; i < count; ++i) {
                    if (g_index[i].loaded) {
                        ++g_loaded_count;
                    }
                }
                rebuild_race_luts();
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
        char pattern[MONSTER_PATH_CAPACITY];
        WIN32_FIND_DATAA data;
        HANDLE find;
        if (!join_path(pattern, sizeof(pattern), g_monster_dir, "*.mon")) {
            set_error("monster catalogue path is too long");
            invalidate_catalog();
            return 0;
        }
        find = FindFirstFileExA(pattern, FindExInfoBasic, &data,
                                FindExSearchNameMatch, 0,
                                FIND_FIRST_EX_LARGE_FETCH);
        if (find == INVALID_HANDLE_VALUE) {
            set_error("cannot enumerate monster directory: %s", g_monster_dir);
            invalidate_catalog();
            return 0;
        }
        do {
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                has_mon_extension(data.cFileName) &&
                !add_index_entry(data.cFileName)) {
                FindClose(find);
                invalidate_catalog();
                return 0;
            }
        } while (FindNextFileA(find, &data));
        FindClose(find);
    }
#else
    {
        DIR* directory = opendir(g_monster_dir);
        struct dirent* entry;
        if (!directory) {
            set_error("cannot enumerate monster directory: %s", g_monster_dir);
            invalidate_catalog();
            return 0;
        }
        while ((entry = readdir(directory)) != 0) {
            if (has_mon_extension(entry->d_name) &&
                !add_index_entry(entry->d_name)) {
                closedir(directory);
                invalidate_catalog();
                return 0;
            }
        }
        closedir(directory);
    }
#endif

    if (g_index_count == 0) {
        set_error("no .mon files found in monster directory");
        invalidate_catalog();
        return 0;
    }
    sort_index();
    rebuild_race_luts();
#if defined(ESP_PLATFORM)
    if (cache_path[0]) {
        FILE* cf = fopen(cache_path, "wb");
        if (cf) {
            uint32_t count = g_index_count;
            fwrite("MONIDX01", 1, 8, cf);
            fwrite(&count, sizeof(uint32_t), 1, cf);
            fwrite(g_index, sizeof(MonsterIndexEntry), count, cf);
            fclose(cf);
        }
    }
#else
    /* Pre-parse all monster definitions once when rebuilding the PC cache so
     * runtime world:mon_spawn never opens or lexes .mon files from disk. */
    for (unsigned i = 0; i < g_index_count; ++i) {
        (void)load_entry(i);
    }
    clear_error();
    if (pc_dir_fp != 0u && pc_cache_path[0]) {
        char tmp_path[MONSTER_PATH_CAPACITY + 8];
        snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", pc_cache_path);
        FILE* cf = fopen(tmp_path, "wb");
        if (cf) {
            uint32_t rec_sz = (uint32_t)sizeof(MonsterIndexEntry);
            uint32_t def_sz = (uint32_t)sizeof(MonsterDefinition);
            uint32_t count = g_index_count;
            int ok = (fwrite("MONIDX03", 1, 8, cf) == 8 &&
                      fwrite(&pc_dir_fp, sizeof(uint64_t), 1, cf) == 1 &&
                      fwrite(&rec_sz, sizeof(uint32_t), 1, cf) == 1 &&
                      fwrite(&def_sz, sizeof(uint32_t), 1, cf) == 1 &&
                      fwrite(&count, sizeof(uint32_t), 1, cf) == 1 &&
                      fwrite(g_index, sizeof(MonsterIndexEntry), count, cf) == count &&
                      fwrite(g_definitions, sizeof(MonsterDefinition), count, cf) == count);
            fclose(cf);
            if (ok) {
#ifdef _WIN32
                MoveFileExA(tmp_path, pc_cache_path, MOVEFILE_REPLACE_EXISTING);
#else
                rename(tmp_path, pc_cache_path);
#endif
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

static unsigned g_home_z_start[16];
static unsigned g_home_z_end[16];
static uint16_t g_home_chunk_head[4096];
static uint16_t g_home_chunk_next[MONSTER_HOME_CATALOG_MAX_HOMES];

static int compare_monster_homes(const void* a, const void* b)
{
    const MonsterHomeDefinition* ha = (const MonsterHomeDefinition*)a;
    const MonsterHomeDefinition* hb = (const MonsterHomeDefinition*)b;
    if (ha->z != hb->z) return (int)ha->z - (int)hb->z;
    if (ha->x != hb->x) return (int)ha->x - (int)hb->x;
    return (int)ha->y - (int)hb->y;
}

int monster_home_catalog_init(const char* map_root)
{
    char dat_dir[MONSTER_PATH_CAPACITY];
    char path[MONSTER_PATH_CAPACITY];
    char line[256];
    FILE* file;
    unsigned line_number = 0;

    invalidate_home_catalog();
    memset(g_home_z_start, 0, sizeof(g_home_z_start));
    memset(g_home_z_end, 0, sizeof(g_home_z_end));
    clear_error();
    if (!g_ready) {
        set_error("monster definitions must be indexed before monster homes");
        return 0;
    }
    if (!map_root || !map_root[0] ||
        !join_path(dat_dir, sizeof(dat_dir), map_root, "dat") ||
        !join_path(path, sizeof(path), dat_dir, "monster.db")) {
        set_error("invalid monster-home catalogue root");
        return 0;
    }
#if !defined(ESP_PLATFORM)
    char pc_home_path[MONSTER_PATH_CAPACITY];
    pc_home_path[0] = '\0';
    uint64_t pc_home_fp = mon_compute_homes_fingerprint(path);
    if (pc_home_fp != 0u &&
        join_path(pc_home_path, sizeof(pc_home_path), map_root, "mon_home_pc.bin")) {
        FILE* cf = fopen(pc_home_path, "rb");
        if (cf) {
            char magic[8];
            uint64_t cached_fp = 0u;
            uint32_t rec_sz = 0u, hcnt = 0u;
            if (fread(magic, 1, 8, cf) == 8 && memcmp(magic, "MHOMES02", 8) == 0 &&
                fread(&cached_fp, sizeof(uint64_t), 1, cf) == 1 && cached_fp == pc_home_fp &&
                fread(&rec_sz, sizeof(uint32_t), 1, cf) == 1 && rec_sz == (uint32_t)sizeof(MonsterHomeDefinition) &&
                fread(&hcnt, sizeof(uint32_t), 1, cf) == 1 && hcnt > 0u && hcnt <= MONSTER_HOME_CATALOG_MAX_HOMES &&
                fread(g_homes, sizeof(MonsterHomeDefinition), hcnt, cf) == hcnt &&
                fread(g_home_z_start, sizeof(unsigned), 16, cf) == 16 &&
                fread(g_home_z_end, sizeof(unsigned), 16, cf) == 16 &&
                fread(g_home_chunk_head, sizeof(uint16_t), 4096, cf) == 4096 &&
                fread(g_home_chunk_next, sizeof(uint16_t), hcnt, cf) == hcnt) {
                fclose(cf);
                g_home_count = hcnt;
                g_home_ready = 1;
                g_monster_homes_pub = g_homes;
                g_monster_home_count_pub = hcnt;
                clear_error();
                return 1;
            }
            fclose(cf);
        }
    }
#endif
    file = fopen(path, "rb");
    if (!file) {
        set_error("cannot open monster-home catalogue: %s", path);
        return 0;
    }
#if defined(ESP_PLATFORM)
    if (g_file_buffer)
#endif
    {
        setvbuf(file, g_file_buffer, _IOFBF, MONSTER_FILE_CAPACITY);
    }
    while (fgets(line, sizeof(line), file)) {
        unsigned race, x, y, z, radius, maximum, regeneration;
        char extra;
        char* cursor = line;
        int fields;
        ++line_number;
        while (*cursor && ascii_is_space(*cursor)) {
            ++cursor;
        }
        if (!*cursor || *cursor == '#') {
            continue;
        }
        /* The original loader uses a zero race as the explicit EOF marker;
         * the distributed file spells it as `0 # zero for end of file`. */
        if (sscanf(cursor, "%u", &race) == 1 && race == 0) {
            break;
        }
        fields = sscanf(cursor, "%u %u %u %u %u %u %u %c",
                        &race, &x, &y, &z, &radius, &maximum,
                        &regeneration, &extra);
        if (fields != 7) {
            fclose(file);
            invalidate_home_catalog();
            set_error("invalid monster-home record at %s:%u", path,
                      line_number);
            return 0;
        }
        /* Homes outside the 16-bit world cannot exist on any map; skip
         * them before their other fields are judged. */
        if (x > 65535u || y > 65535u) {
            continue;
        }
        if (race > 65535u || z > 15u || maximum == 0 || regeneration == 0) {
            fclose(file);
            invalidate_home_catalog();
            set_error("invalid monster-home record at %s:%u", path,
                      line_number);
            return 0;
        }
        if (radius > 255u) radius = 255u;
        if (maximum > 255u) maximum = 255u;
        if (regeneration > 65535u) regeneration = 65535u;
        if (g_home_count >= MONSTER_HOME_CATALOG_MAX_HOMES) {
            break;
        }
        if (find_index_by_race((uint16_t)race) < 0) {
            continue;
        }
        MonsterHomeDefinition* home = &g_homes[g_home_count++];
        home->race_number = (uint16_t)race;
        home->x = (uint16_t)x;
        home->y = (uint16_t)y;
        home->z = (uint8_t)z;
        home->radius = (uint8_t)radius;
        home->maximum = (uint8_t)maximum;
        home->regeneration_seconds = (uint16_t)regeneration;
    }
    if (ferror(file)) {
        fclose(file);
        invalidate_home_catalog();
        set_error("cannot read monster-home catalogue: %s", path);
        return 0;
    }
    fclose(file);
    if (g_home_count == 0) {
        invalidate_home_catalog();
        set_error("no monster homes found in %s", path);
        return 0;
    }
    qsort(g_homes, g_home_count, sizeof(MonsterHomeDefinition), compare_monster_homes);
    for (unsigned i = 0; i < 16; ++i) {
        g_home_z_start[i] = g_home_count;
        g_home_z_end[i] = g_home_count;
    }
    memset(g_home_chunk_head, 0xFF, sizeof(g_home_chunk_head));
    for (unsigned i = 0; i < g_home_count; ++i) {
        uint8_t z = g_homes[i].z;
        if (z < 16) {
            if (g_home_z_start[z] == g_home_count) {
                g_home_z_start[z] = i;
            }
            g_home_z_end[z] = i + 1;
            unsigned b = (((unsigned)z & 3u) << 10) |
                         (((unsigned)(g_homes[i].y >> 6) & 31u) << 5) |
                         ((unsigned)(g_homes[i].x >> 6) & 31u);
            g_home_chunk_next[i] = g_home_chunk_head[b];
            g_home_chunk_head[b] = (uint16_t)i;
        }
    }
    g_home_ready = 1;
    g_monster_homes_pub = g_homes;
    g_monster_home_count_pub = g_home_count;
#if !defined(ESP_PLATFORM)
    if (pc_home_fp != 0u && pc_home_path[0]) {
        char tmp_path[MONSTER_PATH_CAPACITY + 8];
        snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", pc_home_path);
        FILE* cf = fopen(tmp_path, "wb");
        if (cf) {
            uint32_t rec_sz = (uint32_t)sizeof(MonsterHomeDefinition);
            uint32_t hcnt = g_home_count;
            int ok = (fwrite("MHOMES02", 1, 8, cf) == 8 &&
                      fwrite(&pc_home_fp, sizeof(uint64_t), 1, cf) == 1 &&
                      fwrite(&rec_sz, sizeof(uint32_t), 1, cf) == 1 &&
                      fwrite(&hcnt, sizeof(uint32_t), 1, cf) == 1 &&
                      fwrite(g_homes, sizeof(MonsterHomeDefinition), hcnt, cf) == hcnt &&
                      fwrite(g_home_z_start, sizeof(unsigned), 16, cf) == 16 &&
                      fwrite(g_home_z_end, sizeof(unsigned), 16, cf) == 16 &&
                      fwrite(g_home_chunk_head, sizeof(uint16_t), 4096, cf) == 4096 &&
                      fwrite(g_home_chunk_next, sizeof(uint16_t), hcnt, cf) == hcnt);
            fclose(cf);
            if (ok) {
#ifdef _WIN32
                MoveFileExA(tmp_path, pc_home_path, MOVEFILE_REPLACE_EXISTING);
#else
                rename(tmp_path, pc_home_path);
#endif
            } else {
                remove(tmp_path);
            }
        }
    }
#endif
    clear_error();
    return 1;
}

unsigned monster_home_catalog_z_range(uint8_t z, uint16_t min_x, uint16_t max_x,
                                      unsigned* out_end_index)
{
    if (!g_home_ready || z >= 16 || g_home_z_start[z] >= g_home_z_end[z]) {
        if (out_end_index) *out_end_index = 0;
        return 0;
    }
    unsigned lo = g_home_z_start[z];
    unsigned hi = g_home_z_end[z];
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (g_homes[mid].x < min_x) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    unsigned start_idx = lo;
    lo = start_idx;
    hi = g_home_z_end[z];
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (g_homes[mid].x <= max_x) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (out_end_index) *out_end_index = lo;
    return start_idx;
}

int monster_home_catalog_chunk_index(const uint16_t** out_head,
                                     const uint16_t** out_next)
{
    if (!g_home_ready) return 0;
    if (out_head) *out_head = g_home_chunk_head;
    if (out_next) *out_next = g_home_chunk_next;
    return 1;
}

struct MonsterHuntTier {
    const char* file_stem;
    uint16_t level;
};

/* These are readiness estimates for a fully supplied character, rather than
 * experience rewards: a dangerous low-XP caster still needs a higher level.
 * Level one marks harmless wildlife, which can neighbor a hunt but must not
 * become its target.  Unlisted races are treated conservatively as hazards. */
static const MonsterHuntTier g_hunt_tiers[] = {
    {"butterflyblue", 1}, {"butterflypurple", 1}, {"butterflyred", 1},
    {"butterflyyellow", 1}, {"chicken", 1}, {"deer", 1}, {"dog", 1},
    {"flamingo", 1}, {"parrot", 1}, {"pig", 1}, {"rabbit", 1},
    {"sheep", 1}, {"blacksheep", 1}, {"skunk", 1}, {"panda", 1},
    {"rat", 2}, {"caverat", 2}, {"bug", 2}, {"spider", 2},
    {"snake", 2}, {"bat", 2}, {"badger", 2},
    {"troll", 5}, {"frosttroll", 5}, {"swamptroll", 5},
    {"goblin", 5}, {"wolf", 5}, {"winterwolf", 5},
    {"orc", 8}, {"rotworm", 8}, {"skeleton", 8}, {"poisonspider", 8},
    {"bear", 8}, {"polarbear", 8}, {"hyaena", 8}, {"wasp", 8},
    {"dwarf", 12}, {"minotaur", 12}, {"orcspearman", 12},
    {"larva", 12}, {"amazon", 12}, {"valkyrie", 12}, {"bandit", 12},
    {"smuggler", 12}, {"elf", 12}, {"cobra", 12}, {"scorpion", 12},
    {"crab", 12}, {"crocodile", 12}, {"lion", 12}, {"elephant", 12},
    {"centipede", 12}, {"spitnettle", 12},
    {"cyclops", 20}, {"dwarfsoldier", 20}, {"orcwarrior", 20},
    {"minotaurarcher", 20}, {"ghoul", 20}, {"wildwarrior", 20},
    {"elfscout", 20}, {"tiger", 20}, {"warwolf", 20}, {"terrorbird", 20},
    {"dwarfguard", 25}, {"minotaurguard", 25}, {"scarab", 25},
    {"mummy", 25}, {"tarantula", 25}, {"hunter", 25}, {"witch", 25},
    {"stonegolem", 25}, {"gargoyle", 25}, {"cryptshambler", 25},
    {"slime", 25}, {"slime2", 25}, {"kongra", 25}, {"sibang", 25},
    {"dworcfleshhunter", 25}, {"dworcvenomsniper", 25},
    {"orcberserker", 35}, {"orcshaman", 35}, {"minotaurmage", 35},
    {"monk", 35}, {"darkmonk", 35}, {"assassin", 35},
    {"beholder", 35}, {"bonelord", 35}, {"gazer", 35},
    {"demonskeleton", 35}, {"ghost", 35}, {"stalker", 35},
    {"lizardsentinel", 35}, {"lizardtemplar", 35}, {"merlkin", 35},
    {"dworcvoodoomaster", 35}, {"carniphila", 35},
    {"dragon", 45}, {"vampire", 45}, {"ancientscarab", 45},
    {"firedevil", 45}, {"fireelemental", 45}, {"necromancer", 45},
    {"elfarcanist", 45}, {"dwarfgeomancer", 45}, {"orcleader", 45},
    {"orcrider", 45}, {"bonebeast", 45}, {"greendjinn", 45},
    {"bluedjinn", 45}, {"lizardsnakecharmer", 45},
    {"giantspider", 60}, {"hero", 60}, {"blackknight", 60},
    {"banshee", 60}, {"priestess", 60}, {"elderbeholder", 60},
    {"elderbonelord", 60}, {"efreet", 60}, {"marid", 60},
    {"dragonlord", 80}, {"orcwarlord", 80}, {"lich", 80},
    {"hydra", 100}, {"warlock", 100}, {"behemoth", 100},
    {"serpentspawn", 100}, {"yeti", 100}, {"demon", 150}
};

static uint16_t monster_hunt_level(const char* file_stem)
{
    for (unsigned i = 0; i < sizeof(g_hunt_tiers) / sizeof(g_hunt_tiers[0]); ++i) {
        if (strcmp(file_stem, g_hunt_tiers[i].file_stem) == 0) {
            return g_hunt_tiers[i].level;
        }
    }
    return 65535u;
}

static int hunt_has_stronger_neighbor(uint16_t x, uint16_t y, uint8_t z,
                                      uint16_t level,
                                      const uint16_t* race_levels)
{
    const int range = 8;
    const uint16_t min_x = x > range ? (uint16_t)(x - range) : 0;
    const uint16_t max_x = x < 65535 - range ? (uint16_t)(x + range) : 65535u;
    unsigned end = 0;
    unsigned begin = monster_home_catalog_z_range(z, min_x, max_x, &end);
    for (unsigned i = begin; i < end; ++i) {
        const MonsterHomeDefinition* home = &g_homes[i];
        int dy = (int)home->y - (int)y;
        if (dy < -range || dy > range) continue;
        if (home->race_number >= 512 || race_levels[home->race_number] > level) {
            return 1;
        }
    }
    return 0;
}

static unsigned hunt_gcd(unsigned a, unsigned b)
{
    while (b) {
        unsigned remainder = a % b;
        a = b;
        b = remainder;
    }
    return a;
}

int monster_home_catalog_find_hunt(uint16_t level, uint32_t seed,
                                   MonsterHuntArrival arrival, void* context,
                                   MonsterHuntDestination* destination)
{
    if (!g_ready || !g_home_ready || !g_home_count || !arrival ||
        !destination || level < 8 || level > 500) {
        return 0;
    }
    const uint16_t* race_levels = g_race_hunt_levels;
    /* A coprime stride visits every home once in a randomized order without
     * allocating/shuffling a second copy of the map's (up to 10K) homes. */
    seed = seed * 1664525u + 1013904223u;
    unsigned start = (unsigned)(seed % g_home_count);
    seed = seed * 1664525u + 1013904223u;
    unsigned stride = (unsigned)(seed % g_home_count) + 1;
    while (hunt_gcd(stride, g_home_count) != 1) {
        if (++stride > g_home_count) stride = 1;
    }

    uint16_t ceiling = level;
    while (ceiling > 1) {
        uint16_t tier = 0;
        for (unsigned i = 0; i < g_home_count; ++i) {
            uint16_t candidate = race_levels[g_homes[i].race_number];
            if (candidate > tier && candidate <= ceiling) tier = candidate;
        }
        if (tier <= 1) break;
        unsigned index = start;
        unsigned arrival_attempts = 0;
        for (unsigned visited = 0; visited < g_home_count; ++visited) {
            const MonsterHomeDefinition* home = &g_homes[index];
            if (race_levels[home->race_number] == tier &&
                !hunt_has_stronger_neighbor(home->x, home->y, home->z,
                                            level, race_levels)) {
                uint16_t x = 0;
                uint16_t y = 0;
                if (arrival(home, context, &x, &y)) {
                    int dx = (int)x - (int)home->x;
                    int dy = (int)y - (int)home->y;
                    if (dx >= -8 && dx <= 8 && dy >= -8 && dy <= 8 &&
                        !hunt_has_stronger_neighbor(x, y, home->z,
                                                    level, race_levels)) {
                        destination->home_index = (uint16_t)index;
                        destination->race_number = home->race_number;
                        destination->x = x;
                        destination->y = y;
                        destination->z = home->z;
                        destination->recommended_level = tier;
                        return 1;
                    }
                }
                /* Loading map sectors is the expensive part.  Keep each
                 * tier's map probes bounded even on a trimmed SD dataset. */
                if (++arrival_attempts >= 32) break;
            }
            index = (index + stride) % g_home_count;
        }
        ceiling = (uint16_t)(tier - 1);
    }
    return 0;
}

int monster_catalog_ready(void)
{
    return g_ready;
}

unsigned monster_catalog_count(void)
{
    return g_index_count;
}

unsigned monster_catalog_loaded_count(void)
{
    return g_loaded_count;
}

static int lexer_token_text(MonsterLexer* lexer, MonsterToken* token,
                            const char* begin, const char* end, int lower)
{
    unsigned length = (unsigned)(end - begin);
    if (length == 0 || length >= sizeof(token->text)) {
        token->type = MONSTER_TOKEN_INVALID;
        return 0;
    }
    for (unsigned i = 0; i < length; ++i) {
        token->text[i] = lower ? ascii_lower(begin[i]) : begin[i];
    }
    token->text[length] = 0;
    lexer->cursor = end;
    return 1;
}

static int lexer_next(MonsterLexer* lexer, MonsterToken* token)
{
    const char* begin;
    memset(token, 0, sizeof(*token));
    for (;;) {
        while (lexer->cursor < lexer->end && ascii_is_space(*lexer->cursor)) {
            if (*lexer->cursor == '\n') {
                ++lexer->line;
            }
            ++lexer->cursor;
        }
        if (lexer->cursor >= lexer->end) {
            token->type = MONSTER_TOKEN_END;
            return 1;
        }
        if (*lexer->cursor != '#') {
            break;
        }
        while (lexer->cursor < lexer->end && *lexer->cursor != '\n') {
            ++lexer->cursor;
        }
    }

    begin = lexer->cursor;
    if (ascii_is_alpha(*begin) || *begin == '_') {
        const char* end = begin + 1;
        while (end < lexer->end &&
               (ascii_is_alpha(*end) || ascii_is_digit(*end) || *end == '_')) {
            ++end;
        }
        token->type = MONSTER_TOKEN_IDENTIFIER;
        return lexer_token_text(lexer, token, begin, end, 1);
    }
    if (ascii_is_digit(*begin)) {
        const char* end = begin + 1;
        char number_text[32];
        unsigned length;
        char* number_end;
        while (end < lexer->end && ascii_is_digit(*end)) {
            ++end;
        }
        length = (unsigned)(end - begin);
        if (length == 0 || length >= sizeof(number_text)) {
            token->type = MONSTER_TOKEN_INVALID;
            return 0;
        }
        memcpy(number_text, begin, length);
        number_text[length] = 0;
        errno = 0;
        token->number = strtol(number_text, &number_end, 10);
        if (errno || *number_end) {
            token->type = MONSTER_TOKEN_INVALID;
            return 0;
        }
        token->type = MONSTER_TOKEN_NUMBER;
        lexer->cursor = end;
        return 1;
    }
    if (*begin == '"') {
        unsigned length = 0;
        ++lexer->cursor;
        while (lexer->cursor < lexer->end && *lexer->cursor != '"') {
            char c = *lexer->cursor++;
            if (c == '\n' || c == '\r') {
                token->type = MONSTER_TOKEN_INVALID;
                return 0;
            }
            if (c == '\\' && lexer->cursor < lexer->end) {
                c = *lexer->cursor++;
            }
            if (length + 1 >= sizeof(token->text)) {
                token->type = MONSTER_TOKEN_INVALID;
                return 0;
            }
            token->text[length++] = c;
        }
        if (lexer->cursor >= lexer->end || *lexer->cursor != '"') {
            token->type = MONSTER_TOKEN_INVALID;
            return 0;
        }
        ++lexer->cursor;
        token->text[length] = 0;
        token->type = MONSTER_TOKEN_STRING;
        return 1;
    }

    token->type = MONSTER_TOKEN_SYMBOL;
    token->symbol = *lexer->cursor++;
    return 1;
}

static int parser_fail(MonsterParser* parser, const char* message)
{
    if (!parser->failed) {
        set_error("%s:%d: %s", parser->file_name, parser->lexer.line, message);
    }
    parser->failed = 1;
    return 0;
}

static int parser_advance(MonsterParser* parser)
{
    if (!lexer_next(&parser->lexer, &parser->token)) {
        return parser_fail(parser, "invalid or overlong token");
    }
    return 1;
}

static int parser_expect_symbol(MonsterParser* parser, char symbol)
{
    if (parser->token.type != MONSTER_TOKEN_SYMBOL ||
        parser->token.symbol != symbol) {
        return parser_fail(parser, "unexpected token");
    }
    return parser_advance(parser);
}

static int parser_read_int32(MonsterParser* parser, int32_t* value)
{
    int negative = 0;
    long number;
    if (parser->token.type == MONSTER_TOKEN_SYMBOL &&
        parser->token.symbol == '-') {
        negative = 1;
        if (!parser_advance(parser)) {
            return 0;
        }
    }
    if (parser->token.type != MONSTER_TOKEN_NUMBER) {
        return parser_fail(parser, "number expected");
    }
    number = parser->token.number;
    if (number > INT_MAX) {
        return parser_fail(parser, "number is out of range");
    }
    *value = negative ? -(int32_t)number : (int32_t)number;
    return parser_advance(parser);
}

static int parser_read_uint16(MonsterParser* parser, uint16_t* value)
{
    int32_t number;
    if (!parser_read_int32(parser, &number)) {
        return 0;
    }
    if (number < 0 || number > 0xFFFF) {
        return parser_fail(parser, "16-bit unsigned number expected");
    }
    *value = (uint16_t)number;
    return 1;
}

static int parser_read_nonnegative(MonsterParser* parser, uint32_t* value)
{
    int32_t number;
    if (!parser_read_int32(parser, &number)) {
        return 0;
    }
    if (number < 0) {
        return parser_fail(parser, "non-negative number expected");
    }
    *value = (uint32_t)number;
    return 1;
}

static int parser_read_string(MonsterParser* parser, char* out, unsigned outcap)
{
    if (parser->token.type != MONSTER_TOKEN_STRING) {
        return parser_fail(parser, "string expected");
    }
    if (!copy_text(out, outcap, parser->token.text)) {
        return parser_fail(parser, "string is too long");
    }
    return parser_advance(parser);
}

static int parser_skip_value(MonsterParser* parser)
{
    if (parser->token.type == MONSTER_TOKEN_SYMBOL &&
        (parser->token.symbol == '{' || parser->token.symbol == '(')) {
        char open = parser->token.symbol;
        char close = open == '{' ? '}' : ')';
        int depth = 0;
        do {
            if (parser->token.type == MONSTER_TOKEN_END) {
                return parser_fail(parser, "unterminated property");
            }
            if (parser->token.type == MONSTER_TOKEN_SYMBOL) {
                if (parser->token.symbol == open) {
                    ++depth;
                } else if (parser->token.symbol == close) {
                    --depth;
                }
            }
            if (!parser_advance(parser)) {
                return 0;
            }
        } while (depth > 0);
        return 1;
    }
    return parser_advance(parser);
}

static int skill_kind(const char* name)
{
    static const char* names[MONSTER_SKILL_COUNT] = {
        "hitpoints", "gostrength", "carrystrength", "fistfighting",
        "clubfighting", "swordfighting", "axefighting",
        "distancefighting", "shielding", "fishing", "magiclevel",
        "mana", "level", "soulpoints", "eating"
    };
    for (int i = 0; i < MONSTER_SKILL_COUNT; ++i) {
        if (strcmp(name, names[i]) == 0) {
            return i;
        }
    }
    return -1;
}

static int parse_outfit(MonsterParser* parser, MonsterOutfitDefinition* outfit)
{
    if (!parser_expect_symbol(parser, '(') ||
        !parser_read_uint16(parser, &outfit->look_type) ||
        !parser_expect_symbol(parser, ',')) {
        return 0;
    }
    if (outfit->look_type == 0) {
        if (!parser_read_uint16(parser, &outfit->look_item)) {
            return 0;
        }
    } else {
        for (int i = 0; i < 4; ++i) {
            uint16_t color;
            if (!parser_read_uint16(parser, &color) || color > 255) {
                return parser_fail(parser, "outfit color is out of range");
            }
            outfit->colors[i] = (uint8_t)color;
            if (i != 3 && !parser_expect_symbol(parser, '-')) {
                return 0;
            }
        }
    }
    return parser_expect_symbol(parser, ')');
}

static int parse_strategy(MonsterParser* parser, int32_t strategy[4])
{
    if (!parser_expect_symbol(parser, '(')) {
        return 0;
    }
    for (int i = 0; i < 4; ++i) {
        if (!parser_read_int32(parser, &strategy[i])) {
            return 0;
        }
        if (i != 3 && !parser_expect_symbol(parser, ',')) {
            return 0;
        }
    }
    return parser_expect_symbol(parser, ')');
}

static int parse_skills(MonsterParser* parser, MonsterDefinition* definition)
{
    if (!parser_expect_symbol(parser, '{')) {
        return 0;
    }
    if (parser->token.type == MONSTER_TOKEN_SYMBOL &&
        parser->token.symbol == '}') {
        return parser_advance(parser);
    }
    for (;;) {
        int kind;
        MonsterSkillDefinition* skill;
        int32_t values[6];
        if (!parser_expect_symbol(parser, '(')) {
            return 0;
        }
        if (parser->token.type != MONSTER_TOKEN_IDENTIFIER ||
            (kind = skill_kind(parser->token.text)) < 0) {
            return parser_fail(parser, "unknown skill name");
        }
        skill = &definition->skills[kind];
        if (skill->present) {
            return parser_fail(parser, "duplicate skill");
        }
        if (!parser_advance(parser)) {
            return 0;
        }
        for (int i = 0; i < 6; ++i) {
            if (!parser_expect_symbol(parser, ',') ||
                !parser_read_int32(parser, &values[i])) {
                return 0;
            }
        }
        if (!parser_expect_symbol(parser, ')')) {
            return 0;
        }
        skill->present = 1;
        skill->actual = values[0];
        skill->minimum = values[1];
        skill->maximum = values[2];
        skill->next_level = values[3];
        skill->factor_percent = values[4];
        skill->add_level = values[5];

        if (parser->token.type == MONSTER_TOKEN_SYMBOL &&
            parser->token.symbol == '}') {
            return parser_advance(parser);
        }
        if (!parser_expect_symbol(parser, ',')) {
            return 0;
        }
        if (parser->token.type == MONSTER_TOKEN_SYMBOL &&
            parser->token.symbol == '}') {
            return parser_advance(parser);
        }
    }
}

static int parse_inventory(MonsterParser* parser,
                           MonsterDefinition* definition)
{
    if (!parser_expect_symbol(parser, '{')) {
        return 0;
    }
    if (parser->token.type == MONSTER_TOKEN_SYMBOL &&
        parser->token.symbol == '}') {
        return parser_advance(parser);
    }
    for (;;) {
        MonsterLootDefinition loot;
        if (definition->loot_count >= MONSTER_CATALOG_MAX_LOOT) {
            return parser_fail(parser, "monster loot table exceeds fixed limit");
        }
        memset(&loot, 0, sizeof(loot));
        if (!parser_expect_symbol(parser, '(') ||
            !parser_read_uint16(parser, &loot.object_id) ||
            !parser_expect_symbol(parser, ',') ||
            !parser_read_uint16(parser, &loot.maximum) ||
            !parser_expect_symbol(parser, ',') ||
            !parser_read_uint16(parser, &loot.probability) ||
            !parser_expect_symbol(parser, ')')) {
            return 0;
        }
        if (loot.maximum == 0 || loot.probability > 1000) {
            return parser_fail(parser, "invalid monster loot entry");
        }
        definition->loot[definition->loot_count++] = loot;

        if (parser->token.type == MONSTER_TOKEN_SYMBOL &&
            parser->token.symbol == '}') {
            return parser_advance(parser);
        }
        if (!parser_expect_symbol(parser, ',')) {
            return 0;
        }
        if (parser->token.type == MONSTER_TOKEN_SYMBOL &&
            parser->token.symbol == '}') {
            return parser_advance(parser);
        }
    }
}

static int parse_blood(MonsterParser* parser, uint8_t* blood)
{
    if (parser->token.type != MONSTER_TOKEN_IDENTIFIER) {
        return parser_fail(parser, "blood type expected");
    }
    if (strcmp(parser->token.text, "blood") == 0) {
        *blood = MONSTER_BLOOD_BLOOD;
    } else if (strcmp(parser->token.text, "slime") == 0) {
        *blood = MONSTER_BLOOD_SLIME;
    } else if (strcmp(parser->token.text, "bones") == 0) {
        *blood = MONSTER_BLOOD_BONES;
    } else if (strcmp(parser->token.text, "fire") == 0) {
        *blood = MONSTER_BLOOD_FIRE;
    } else if (strcmp(parser->token.text, "energy") == 0) {
        *blood = MONSTER_BLOOD_ENERGY;
    } else {
        return parser_fail(parser, "unknown blood type");
    }
    return parser_advance(parser);
}

static int parse_flags(MonsterParser* parser, MonsterDefinition* definition)
{
    if (!parser_expect_symbol(parser, '{')) {
        return 0;
    }
    if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == '}') {
        return parser_advance(parser);
    }
    for (;;) {
        if (parser->token.type != MONSTER_TOKEN_IDENTIFIER) {
            return parser_fail(parser, "flag identifier expected");
        }
        if (strcmp(parser->token.text, "distancefighting") == 0) {
            definition->distance_fighting = 1;
        } else if (strcmp(parser->token.text, "seeinvisible") == 0) {
            definition->see_invisible = 1;
        } else if (strcmp(parser->token.text, "nopoison") == 0) {
            definition->immune_poison = 1;
        } else if (strcmp(parser->token.text, "noburning") == 0) {
            definition->immune_fire = 1;
        } else if (strcmp(parser->token.text, "noenergy") == 0) {
            definition->immune_energy = 1;
        } else if (strcmp(parser->token.text, "noparalyze") == 0) {
            definition->immune_paralyze = 1;
        }
        if (!parser_advance(parser)) {
            return 0;
        }
        if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == '}') {
            return parser_advance(parser);
        }
        if (!parser_expect_symbol(parser, ',')) {
            return 0;
        }
        if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == '}') {
            return parser_advance(parser);
        }
    }
}

static int parse_talk(MonsterParser* parser, MonsterDefinition* definition)
{
    if (!parser_expect_symbol(parser, '{')) {
        return 0;
    }
    if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == '}') {
        return parser_advance(parser);
    }
    for (;;) {
        char phrase[MONSTER_TOKEN_CAPACITY];
        if (!parser_read_string(parser, phrase, sizeof(phrase))) {
            return 0;
        }
        if (definition->talk_count < MONSTER_CATALOG_MAX_TALK) {
            uint8_t idx = definition->talk_count;
            const char* text = phrase;
            int is_yell = 0;
            if (phrase[0] == '#' && (phrase[1] == 'Y' || phrase[1] == 'y') && phrase[2] == ' ') {
                is_yell = 1;
                text = phrase + 3;
            }
            copy_text(definition->talk_words[idx], sizeof(definition->talk_words[idx]), text);
            definition->talk_is_yell[idx] = (uint8_t)is_yell;
            definition->talk_count++;
        }
        if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == '}') {
            return parser_advance(parser);
        }
        if (!parser_expect_symbol(parser, ',')) {
            return 0;
        }
        if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == '}') {
            return parser_advance(parser);
        }
    }
}

static int parse_parenthesized_args(MonsterParser* parser, int32_t* out_args, int max_args, int* out_count)
{
    int count = 0;
    int depth = 1;
    if (!parser_expect_symbol(parser, '(')) {
        return 0;
    }
    while (depth > 0) {
        if (parser->token.type == MONSTER_TOKEN_END) {
            return parser_fail(parser, "unterminated parenthesized expression");
        }
        if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == '(') {
            depth++;
            if (!parser_advance(parser)) return 0;
            continue;
        }
        if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == ')') {
            depth--;
            if (!parser_advance(parser)) return 0;
            continue;
        }
        if (depth >= 1 && (parser->token.type == MONSTER_TOKEN_NUMBER ||
            (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == '-'))) {
            int32_t val = 0;
            if (!parser_read_int32(parser, &val)) {
                return 0;
            }
            if (count < max_args) {
                out_args[count++] = val;
            }
            if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == ',') {
                if (!parser_advance(parser)) return 0;
            }
            continue;
        }
        if (!parser_advance(parser)) {
            return 0;
        }
    }
    if (out_count) {
        *out_count = count;
    }
    return 1;
}

static int parse_spells(MonsterParser* parser, MonsterDefinition* definition)
{
    if (!parser_expect_symbol(parser, '{')) {
        return 0;
    }
    if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == '}') {
        return parser_advance(parser);
    }
    for (;;) {
        char target_name[MONSTER_TOKEN_CAPACITY];
        char action_name[MONSTER_TOKEN_CAPACITY];
        int32_t target_args[8];
        int32_t action_args[8];
        int target_arg_count = 0;
        int action_arg_count = 0;
        uint32_t chance = 0;
        memset(target_args, 0, sizeof(target_args));
        memset(action_args, 0, sizeof(action_args));

        if (parser->token.type != MONSTER_TOKEN_IDENTIFIER ||
            !copy_text(target_name, sizeof(target_name), parser->token.text) ||
            !parser_advance(parser)) {
            return parser_fail(parser, "spell target expected");
        }
        if (!parse_parenthesized_args(parser, target_args, 8, &target_arg_count)) {
            return 0;
        }
        if (!parser_expect_symbol(parser, '-') || !parser_expect_symbol(parser, '>')) {
            return 0;
        }
        if (parser->token.type != MONSTER_TOKEN_IDENTIFIER ||
            !copy_text(action_name, sizeof(action_name), parser->token.text) ||
            !parser_advance(parser)) {
            return parser_fail(parser, "spell action expected");
        }
        if (!parse_parenthesized_args(parser, action_args, 8, &action_arg_count)) {
            return 0;
        }
        if (!parser_expect_symbol(parser, ':')) {
            return 0;
        }
        if (!parser_read_nonnegative(parser, &chance)) {
            return 0;
        }

        if (definition->spell_count < MONSTER_CATALOG_MAX_SPELLS) {
            MonsterSpellDefinition spell;
            memset(&spell, 0, sizeof(spell));
            spell.chance = (uint8_t)(chance > 100u ? 100u : chance);
            if (strcmp(target_name, "victim") == 0) {
                spell.target_type = MONSTER_SPELL_TARGET_VICTIM;
                spell.range = (uint8_t)(target_args[0] > 0 ? target_args[0] : 1);
                spell.missile = (uint8_t)target_args[1];
                spell.effect = (uint8_t)target_args[2];
            } else if (strcmp(target_name, "destination") == 0) {
                spell.target_type = MONSTER_SPELL_TARGET_DESTINATION;
                spell.range = (uint8_t)(target_args[0] > 0 ? target_args[0] : 1);
                spell.missile = (uint8_t)target_args[1];
                spell.effect = (uint8_t)target_args[2];
                spell.radius = (uint8_t)target_args[3];
            } else if (strcmp(target_name, "angle") == 0) {
                spell.target_type = MONSTER_SPELL_TARGET_ANGLE;
                spell.range = (uint8_t)(target_args[1] > 0 ? target_args[1] : 4);
                spell.effect = (uint8_t)target_args[2];
            } else if (strcmp(target_name, "actor") == 0) {
                spell.target_type = MONSTER_SPELL_TARGET_ACTOR;
                spell.effect = (uint8_t)target_args[0];
            } else if (strcmp(target_name, "origin") == 0) {
                spell.target_type = MONSTER_SPELL_TARGET_ORIGIN;
                spell.range = (uint8_t)target_args[0];
                spell.effect = (uint8_t)target_args[1];
            }

            if (strcmp(action_name, "damage") == 0) {
                spell.damage_type = (uint16_t)action_args[0];
                spell.max_value = (uint16_t)action_args[1];
                spell.min_value = (uint16_t)action_args[2];
            } else if (strcmp(action_name, "healing") == 0) {
                spell.is_healing = 1;
                spell.max_value = (uint16_t)action_args[0];
                spell.min_value = (uint16_t)action_args[1];
            } else if (strcmp(action_name, "summon") == 0) {
                spell.is_summon = 1;
                spell.summon_race = (uint16_t)action_args[0];
                spell.summon_max = (uint8_t)(action_args[1] > 0 ? action_args[1] : 1);
            } else if (strcmp(action_name, "field") == 0) {
                spell.is_field = 1;
                spell.field_type = (uint8_t)action_args[0];
            } else if (strcmp(action_name, "speed") == 0) {
                spell.speed_delta = (int16_t)action_args[0];
                spell.duration_sec = (uint16_t)(action_args[2] > 0 ? action_args[2] : 10);
            } else if (strcmp(action_name, "drunken") == 0) {
                spell.is_drunken = 1;
                spell.duration_sec = (uint16_t)(action_args[2] > 0 ? action_args[2] : 15);
            } else if (strcmp(action_name, "outfit") == 0) {
                spell.is_outfit = 1;
                spell.outfit_looktype = (uint16_t)(action_args[0] > 0 ? action_args[0] : 0);
                spell.outfit_lookitem = (action_args[0] == 0 && action_arg_count >= 2 && action_args[1] > 0)
                    ? (uint16_t)action_args[1] : 0;
                spell.duration_sec = (uint16_t)((action_arg_count > 0 && action_args[action_arg_count - 1] > 0)
                    ? action_args[action_arg_count - 1] : 10);
            }

            if (spell.target_type != MONSTER_SPELL_TARGET_NONE) {
                definition->spells[definition->spell_count++] = spell;
            }
        }

        if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == '}') {
            return parser_advance(parser);
        }
        if (!parser_expect_symbol(parser, ',')) {
            return 0;
        }
        if (parser->token.type == MONSTER_TOKEN_SYMBOL && parser->token.symbol == '}') {
            return parser_advance(parser);
        }
    }
}

static int parse_definition(const char* file_name, const char* data,
                            unsigned length, MonsterDefinition* definition)
{
    MonsterParser parser;
    uint16_t race_number;
    int got_name = 0;
    int got_outfit = 0;
    int got_corpse = 0;
    int got_skills = 0;

    memset(definition, 0, sizeof(*definition));
    memset(&parser, 0, sizeof(parser));
    parser.lexer.cursor = data;
    parser.lexer.end = data + length;
    parser.lexer.line = 1;
    parser.file_name = file_name;
    if (!parser_advance(&parser)) {
        return 0;
    }

    /* LoadRace requires RaceNumber to be the first declared property. */
    if (parser.token.type != MONSTER_TOKEN_IDENTIFIER ||
        strcmp(parser.token.text, "racenumber") != 0 ||
        !parser_advance(&parser) ||
        !parser_expect_symbol(&parser, '=') ||
        !parser_read_uint16(&parser, &race_number) ||
        race_number < 1 || race_number >= 512) {
        return parser_fail(&parser, "valid RaceNumber expected first");
    }
    definition->race_number = race_number;
    definition->outfit.look_type = race_number;

    while (parser.token.type != MONSTER_TOKEN_END) {
        char property[MONSTER_TOKEN_CAPACITY];
        if (parser.token.type != MONSTER_TOKEN_IDENTIFIER ||
            !copy_text(property, sizeof(property), parser.token.text) ||
            !parser_advance(&parser) ||
            !parser_expect_symbol(&parser, '=')) {
            return parser_fail(&parser, "monster property expected");
        }

        if (strcmp(property, "name") == 0) {
            if (!parser_read_string(&parser, definition->name,
                                    sizeof(definition->name))) {
                return 0;
            }
            got_name = 1;
        } else if (strcmp(property, "article") == 0) {
            if (!parser_read_string(&parser, definition->article,
                                    sizeof(definition->article))) {
                return 0;
            }
        } else if (strcmp(property, "outfit") == 0) {
            if (!parse_outfit(&parser, &definition->outfit)) {
                return 0;
            }
            got_outfit = 1;
        } else if (strcmp(property, "corpse") == 0) {
            if (!parser_read_uint16(&parser, &definition->male_corpse)) {
                return 0;
            }
            definition->female_corpse = definition->male_corpse;
            got_corpse = 1;
        } else if (strcmp(property, "corpses") == 0) {
            if (!parser_read_uint16(&parser, &definition->male_corpse) ||
                !parser_expect_symbol(&parser, ',') ||
                !parser_read_uint16(&parser, &definition->female_corpse)) {
                return 0;
            }
            got_corpse = 1;
        } else if (strcmp(property, "blood") == 0) {
            if (!parse_blood(&parser, &definition->blood)) {
                return 0;
            }
        } else if (strcmp(property, "experience") == 0) {
            if (!parser_read_nonnegative(&parser, &definition->experience)) {
                return 0;
            }
        } else if (strcmp(property, "summoncost") == 0) {
            if (!parser_read_nonnegative(&parser, &definition->summon_cost)) {
                return 0;
            }
        } else if (strcmp(property, "fleethreshold") == 0) {
            if (!parser_read_int32(&parser, &definition->flee_threshold)) {
                return 0;
            }
        } else if (strcmp(property, "attack") == 0) {
            if (!parser_read_int32(&parser, &definition->attack)) {
                return 0;
            }
        } else if (strcmp(property, "defend") == 0) {
            if (!parser_read_int32(&parser, &definition->defend)) {
                return 0;
            }
        } else if (strcmp(property, "armor") == 0) {
            if (!parser_read_int32(&parser, &definition->armor)) {
                return 0;
            }
        } else if (strcmp(property, "losetarget") == 0) {
            if (!parser_read_int32(&parser, &definition->lose_target)) {
                return 0;
            }
        } else if (strcmp(property, "strategy") == 0) {
            if (!parse_strategy(&parser, definition->strategy)) {
                return 0;
            }
        } else if (strcmp(property, "skills") == 0) {
            if (!parse_skills(&parser, definition)) {
                return 0;
            }
            got_skills = 1;
        } else if (strcmp(property, "inventory") == 0) {
            if (!parse_inventory(&parser, definition)) {
                return 0;
            }
        } else if (strcmp(property, "flags") == 0) {
            if (!parse_flags(&parser, definition)) {
                return 0;
            }
        } else if (strcmp(property, "talk") == 0) {
            if (!parse_talk(&parser, definition)) {
                return 0;
            }
        } else if (strcmp(property, "spells") == 0) {
            if (!parse_spells(&parser, definition)) {
                return 0;
            }
        } else if (!parser_skip_value(&parser)) {
            return 0;
        }
    }

    if (!got_name || !definition->name[0] || !got_outfit || !got_corpse ||
        !got_skills ||
        !definition->skills[MONSTER_SKILL_HIT_POINTS].present ||
        !definition->skills[MONSTER_SKILL_GO_STRENGTH].present ||
        !definition->skills[MONSTER_SKILL_FIST_FIGHTING].present) {
        return parser_fail(&parser, "required monster field is missing");
    }

    definition->hit_points =
        definition->skills[MONSTER_SKILL_HIT_POINTS].actual;
    definition->max_hit_points =
        definition->skills[MONSTER_SKILL_HIT_POINTS].maximum;
    definition->go_strength =
        definition->skills[MONSTER_SKILL_GO_STRENGTH].actual;
    if (definition->go_strength > (INT_MAX - 80) / 2 ||
        definition->go_strength < (INT_MIN + 80) / 2) {
        return parser_fail(&parser, "GoStrength is out of range");
    }
    definition->speed = definition->go_strength * 2 + 80;
    definition->fist_fighting =
        definition->skills[MONSTER_SKILL_FIST_FIGHTING].actual;
    return 1;
}

static const MonsterDefinition* load_entry(unsigned index)
{
    char path[MONSTER_PATH_CAPACITY];
    FILE* file;
    size_t length;
    MonsterDefinition parsed;
    char parsed_name[MONSTER_CATALOG_NAME_CAPACITY];

    if (index >= g_index_count) {
        set_error("monster index is out of range");
        return 0;
    }
    if (g_index[index].loaded) {
        clear_error();
        return &g_definitions[index];
    }
    if (!join_path(path, sizeof(path), g_monster_dir,
                   g_index[index].file_name)) {
        set_error("monster definition path is too long");
        return 0;
    }
    file = fopen(path, "rb");
    if (!file) {
        set_error("cannot open monster definition: %s", path);
        return 0;
    }
    length = fread(g_file_buffer, 1, MONSTER_FILE_CAPACITY - 1, file);
    if (ferror(file)) {
        fclose(file);
        set_error("cannot read monster definition: %s", path);
        return 0;
    }
    if (length == MONSTER_FILE_CAPACITY - 1 && fgetc(file) != EOF) {
        fclose(file);
        set_error("monster definition is too large: %s", path);
        return 0;
    }
    fclose(file);
    g_file_buffer[length] = 0;
    clear_error();
    if (!parse_definition(g_index[index].file_name, g_file_buffer,
                          (unsigned)length, &parsed)) {
        return 0;
    }
    if (!normalize_name(parsed_name, sizeof(parsed_name), parsed.name) ||
        parsed.race_number != g_index[index].race_number ||
        strcmp(parsed_name, g_index[index].lookup_name) != 0) {
        set_error("monster identity changed after indexing: %s",
                  g_index[index].file_name);
        return 0;
    }
    g_definitions[index] = parsed;
    g_index[index].loaded = 1;
    ++g_loaded_count;
    clear_error();
    return &g_definitions[index];
}

const MonsterDefinition* monster_catalog_find_name(const char* name)
{
    char normalized[MONSTER_CATALOG_NAME_CAPACITY];
    if (!g_ready) {
        set_error("monster catalogue is not initialized");
        return 0;
    }
    if (!normalize_name(normalized, sizeof(normalized), name)) {
        set_error("invalid monster name");
        return 0;
    }
    /* An exact file stem disambiguates races which intentionally share the
     * same display Name (for example demon.mon and illusion.mon). */
    for (unsigned i = 0; i < g_index_count; ++i) {
        if (strcmp(normalized, g_index[i].file_stem) == 0) {
            if (g_index[i].loaded) {
                if (g_last_error[0]) g_last_error[0] = 0;
                return &g_definitions[i];
            }
            return load_entry(i);
        }
    }
    for (unsigned i = 0; i < g_index_count; ++i) {
        if (strcmp(normalized, g_index[i].lookup_name) == 0) {
            if (g_index[i].loaded) {
                if (g_last_error[0]) g_last_error[0] = 0;
                return &g_definitions[i];
            }
            return load_entry(i);
        }
    }
    set_error("unknown monster: %s", name);
    return 0;
}

const MonsterDefinition* monster_catalog_find_race(uint16_t race_number)
{
    if (g_ready && race_number < 512u) {
        int idx = (int)g_race_to_index[race_number];
        if (idx >= 0) {
            if (g_index[(unsigned)idx].loaded) {
                if (g_last_error[0]) g_last_error[0] = 0;
                return &g_definitions[(unsigned)idx];
            }
            return load_entry((unsigned)idx);
        }
    }
    if (!g_ready) {
        set_error("monster catalogue is not initialized");
        return 0;
    }
    set_error("unknown monster RaceNumber: %u", race_number);
    return 0;
}

const MonsterDefinition* monster_catalog_fallback(void)
{
    if (!g_fallback_ready) {
        MonsterSkillDefinition* skill;
        memset(&g_fallback, 0, sizeof(g_fallback));
        g_fallback.race_number = 21;
        copy_text(g_fallback.name, sizeof(g_fallback.name), "rat");
        copy_text(g_fallback.article, sizeof(g_fallback.article), "a");
        g_fallback.outfit.look_type = 21;
        g_fallback.male_corpse = 3994;
        g_fallback.female_corpse = 3994;
        g_fallback.blood = MONSTER_BLOOD_BLOOD;
        g_fallback.experience = 5;
        g_fallback.summon_cost = 200;
        g_fallback.flee_threshold = 5;
        g_fallback.attack = 7;
        g_fallback.defend = 3;
        g_fallback.armor = 1;
        g_fallback.strategy[0] = 100;

        skill = &g_fallback.skills[MONSTER_SKILL_HIT_POINTS];
        skill->present = 1;
        skill->actual = 20;
        skill->maximum = 20;
        skill = &g_fallback.skills[MONSTER_SKILL_GO_STRENGTH];
        skill->present = 1;
        skill->actual = 27;
        skill->maximum = 27;
        skill = &g_fallback.skills[MONSTER_SKILL_FIST_FIGHTING];
        skill->present = 1;
        skill->actual = 15;
        skill->minimum = 15;
        skill->maximum = 15;
        skill->next_level = 100;
        skill->factor_percent = 1200;
        skill->add_level = 1;
        g_fallback.hit_points = 20;
        g_fallback.max_hit_points = 20;
        g_fallback.go_strength = 27;
        g_fallback.speed = 134;
        g_fallback.fist_fighting = 15;

        g_fallback.loot_count = 3;
        g_fallback.loot[0].object_id = 3607;
        g_fallback.loot[0].maximum = 1;
        g_fallback.loot[0].probability = 400;
        g_fallback.loot[1].object_id = 3031;
        g_fallback.loot[1].maximum = 4;
        g_fallback.loot[1].probability = 700;
        g_fallback.loot[2].object_id = 3492;
        g_fallback.loot[2].maximum = 3;
        g_fallback.loot[2].probability = 500;
        g_fallback_ready = 1;
    }
    return &g_fallback;
}

const char* monster_catalog_last_error(void)
{
    return g_last_error;
}
