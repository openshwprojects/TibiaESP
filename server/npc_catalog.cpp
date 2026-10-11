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
#define NPC_LINE_CAPACITY 512
#define NPC_ERROR_CAPACITY 256

struct NpcRuleAction {
    char response[256];
    uint8_t has_response;
    uint8_t idle;
};

static NpcDefinition g_definitions[NPC_CATALOG_MAX_NPCS];
static char g_npc_dir[NPC_PATH_CAPACITY];
static char g_last_error[NPC_ERROR_CAPACITY];
static unsigned g_count;
static int g_ready;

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
    fclose(file);
    if (got != 255u) {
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
    return 1;
}

static int add_definition(const char* file_name)
{
    NpcDefinition definition;
    int in_rookgaard;
    if (!read_definition_header(file_name, &definition, &in_rookgaard)) {
        return 0;
    }
    if (!in_rookgaard) {
        return 1;
    }
    if (g_count >= NPC_CATALOG_MAX_NPCS) {
        set_error("too many Rookgaard NPC definitions (maximum %d)",
                  NPC_CATALOG_MAX_NPCS);
        return 0;
    }
    for (unsigned i = 0; i < g_count; ++i) {
        if (ascii_equal(g_definitions[i].name, definition.name)) {
            set_error("duplicate Rookgaard NPC name: %s", definition.name);
            return 0;
        }
        if (g_definitions[i].home_x == definition.home_x &&
            g_definitions[i].home_y == definition.home_y &&
            g_definitions[i].home_z == definition.home_z) {
            set_error("duplicate Rookgaard NPC home: %s", definition.name);
            return 0;
        }
    }
    g_definitions[g_count++] = definition;
    return 1;
}

static void sort_definitions(void)
{
    for (unsigned i = 1; i < g_count; ++i) {
        NpcDefinition value = g_definitions[i];
        unsigned j = i;
        while (j > 0 && strcmp(g_definitions[j - 1].file_name,
                               value.file_name) > 0) {
            g_definitions[j] = g_definitions[j - 1];
            --j;
        }
        g_definitions[j] = value;
    }
}

static void invalidate_catalog(void)
{
    memset(g_definitions, 0, sizeof(g_definitions));
    g_npc_dir[0] = 0;
    g_count = 0;
    g_ready = 0;
}

int npc_catalog_init(const char* map_root)
{
    invalidate_catalog();
    clear_error();
    if (!map_root || !map_root[0] ||
        !join_path(g_npc_dir, sizeof(g_npc_dir), map_root, "npc")) {
        set_error("invalid NPC catalogue root");
        return 0;
    }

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
        find = FindFirstFileA(pattern, &data);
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
    for (unsigned i = 0; i < g_count; ++i) {
        const char* file = g_definitions[i].file_name;
        const char* dot = strrchr(file, '.');
        size_t stem = dot ? (size_t)(dot - file) : strlen(file);
        if (ascii_equal(g_definitions[i].name, name)) {
            clear_error();
            return &g_definitions[i];
        }
        if (strlen(name) == stem) {
            size_t j = 0;
            while (j < stem && ascii_lower(name[j]) == ascii_lower(file[j])) {
                ++j;
            }
            if (j == stem) {
                clear_error();
                return &g_definitions[i];
            }
        }
    }
    set_error("unknown Rookgaard NPC: %s", name);
    return 0;
}

static const char* find_arrow(char* line)
{
    int quoted = 0;
    for (char* p = line; p[0] && p[1]; ++p) {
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
        if (i == length && !ascii_is_word(p[i])) {
            const char* end = p + i;
            if (require_end) {
                while (*end && ascii_is_space(*end)) ++end;
                if (*end) continue;
            }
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
    *text_cursor = found + length;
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

static int match_rule(char* lhs, uint8_t situation,
                      const NpcReplyContext* context, const char* text,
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
        } else if (ascii_equal(condition, "ADDRESS")) {
            if (situation != NPC_SITUATION_ADDRESS) return 0;
        } else if (ascii_equal(condition, "BUSY")) {
            if (situation != NPC_SITUATION_BUSY) return 0;
        } else if (ascii_equal(condition, "VANISH")) {
            if (situation != NPC_SITUATION_VANISH) return 0;
        } else if (ascii_equal(condition, "male")) {
            if (context->sex != NPC_SEX_MALE) return 0;
        } else if (ascii_equal(condition, "female")) {
            if (context->sex != NPC_SEX_FEMALE) return 0;
        } else if (ascii_equal(condition, "premium")) {
            if (!context->premium) return 0;
        } else if (ascii_starts_with(condition, "level")) {
            if (!compare_level(condition, context->level)) return 0;
        } else {
            /* Inventory, quest, topic, spell, vocation, and combat-state
             * expressions are intentionally not guessed by this safe subset. */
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
                             NpcRuleAction* action)
{
    const char* p = rhs;
    memset(action, 0, sizeof(*action));
    while (*p && ascii_is_space(*p)) ++p;
    if (*p == '*') {
        *action = *previous;
        return 1;
    }
    action->idle = contains_identifier(rhs, "Idle") ? 1 : 0;
    while (*p) {
        if (*p != '"') {
            ++p;
            continue;
        }
        ++p;
        unsigned length = 0;
        while (*p && *p != '"') {
            char c = *p++;
            if (c == '\\' && *p) c = *p++;
            if (length + 1 >= sizeof(action->response)) return 0;
            action->response[length++] = c;
        }
        if (*p != '"') return 0;
        action->response[length] = 0;
        action->has_response = 1;
        return 1;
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
                           const NpcReplyContext* context)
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
                      int* idle)
{
    char path[NPC_PATH_CAPACITY];
    char line[NPC_LINE_CAPACITY];
    NpcRuleAction previous;
    NpcRuleAction best;
    int best_conditions = -1;
    int matched = 0;
    FILE* file;

    if (response && response_capacity) response[0] = 0;
    if (idle) *idle = 0;
    if (!g_ready || !definition || !context || !text || !response ||
        response_capacity == 0 || !idle || situation > NPC_SITUATION_VANISH) {
        set_error("invalid NPC reply request");
        return 0;
    }
    if (!join_path(path, sizeof(path), g_npc_dir, definition->file_name)) {
        set_error("NPC definition path is too long");
        return 0;
    }
    file = fopen(path, "rb");
    if (!file) {
        set_error("cannot open NPC definition: %s", path);
        return 0;
    }
    memset(&previous, 0, sizeof(previous));
    memset(&best, 0, sizeof(best));

    while (fgets(line, sizeof(line), file)) {
        char* content = trim(line);
        const char* arrow = find_arrow(content);
        NpcRuleAction action;
        if (!arrow) continue;
        char* mutable_arrow = (char*)arrow;
        *mutable_arrow = 0;
        char* lhs = trim(content);
        const char* rhs = trim(mutable_arrow + 2);
        if (!parse_rule_action(rhs, &previous, &action)) {
            fclose(file);
            set_error("invalid or overlong NPC action in %s",
                      definition->file_name);
            return 0;
        }
        previous = action;

        int conditions = 0;
        int short_circuit = 0;
        if (match_rule(lhs, situation, context, text,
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
    clear_error();
    if (!matched) return 0;
    *idle = best.idle;
    if (best.has_response &&
        !format_response(response, response_capacity, best.response, context)) {
        set_error("formatted NPC response is too long: %s", definition->name);
        response[0] = 0;
        return 0;
    }
    return 1;
}

const char* npc_catalog_last_error(void)
{
    return g_last_error;
}
