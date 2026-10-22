/*
 * houses.cpp - House system core & door access management
 */
#include "houses.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
static House* g_houses = NULL;
static HouseFieldEntry* g_house_fields = NULL;
static char* g_house_line_buf = NULL;
#else
static House g_houses[MAX_HOUSES];
static HouseFieldEntry g_house_fields[MAX_HOUSE_FIELDS];
static char g_house_line_buf[12288];
#endif
static int      g_house_count = 0;
static int      g_houses_from_cache = 0;
static uint32_t g_house_field_count = 0;
static uint32_t g_house_field_z_start[16];
static uint32_t g_house_field_z_end[16];
static char     g_owners_file[256];

struct HouseAreaPrice {
    uint16_t area_id;
    uint16_t sqm_price;
};

static int name_equals_ci(const char* a, const char* b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
        ++a;
        ++b;
    }
    return (*a == '\0' && *b == '\0');
}

static void trim_string(char* str)
{
    if (!str) return;
    char* start = str;
    while (*start && isspace((unsigned char)*start)) {
        start++;
    }
    if (start != str) {
        memmove(str, start, strlen(start) + 1);
    }
    size_t len = strlen(str);
    while (len > 0 && (isspace((unsigned char)str[len - 1]) || str[len - 1] == '\r' || str[len - 1] == '\n' || str[len - 1] == '"')) {
        str[len - 1] = '\0';
        len--;
    }
    if (str[0] == '"') {
        memmove(str, str + 1, strlen(str));
    }
}

static void add_house_tile(House* h, uint16_t house_index, uint16_t x, uint16_t y, uint8_t z)
{
    if (!h) return;
    if (h->tile_count == 0) {
        h->min_x = x;
        h->max_x = x;
        h->min_y = y;
        h->max_y = y;
        h->min_z = z;
        h->max_z = z;
    } else {
        if (x < h->min_x) h->min_x = x;
        if (x > h->max_x) h->max_x = x;
        if (y < h->min_y) h->min_y = y;
        if (y > h->max_y) h->max_y = y;
        if (z < h->min_z) h->min_z = z;
        if (z > h->max_z) h->max_z = z;
    }
    h->tile_count++;
    if (g_house_field_count < MAX_HOUSE_FIELDS) {
        HouseFieldEntry* fe = &g_house_fields[g_house_field_count++];
        fe->x = x;
        fe->y = y;
        fe->z = z;
        fe->pad = 0;
        fe->house_index = house_index;
    }
}

static int compare_house_field(const void* a, const void* b)
{
    const HouseFieldEntry* fa = (const HouseFieldEntry*)a;
    const HouseFieldEntry* fb = (const HouseFieldEntry*)b;
    if (fa->z != fb->z) return (int)fa->z - (int)fb->z;
    if (fa->x != fb->x) return (int)fa->x - (int)fb->x;
    if (fa->y != fb->y) return (int)fa->y - (int)fb->y;
    return (int)fa->house_index - (int)fb->house_index;
}

static void build_house_spatial_index(void)
{
    for (int z = 0; z < 16; ++z) {
        g_house_field_z_start[z] = g_house_field_count;
        g_house_field_z_end[z] = g_house_field_count;
    }
    if (g_house_field_count > 1) {
        qsort(g_house_fields, g_house_field_count, sizeof(HouseFieldEntry), compare_house_field);
    }
    for (uint32_t i = 0; i < g_house_field_count; ++i) {
        uint8_t z = g_house_fields[i].z;
        if (z < 16) {
            if (g_house_field_z_start[z] == g_house_field_count) {
                g_house_field_z_start[z] = i;
            }
            g_house_field_z_end[z] = i + 1;
        }
    }
}

static int house_id_used(uint32_t id)
{
    for (int i = 0; i < g_house_count; ++i) {
        if (g_houses[i].id == id) return 1;
    }
    return 0;
}

/* Three small demo houses by the Rookgaard temple, used by the house tests.
 * They are added after the map's own houses and only when the map does not
 * already use their ids: a generated world such as Espgard has houses 1001+
 * of its own, and its temple courtyard is where these would stand. */
static void setup_default_houses(void)
{
    if (house_id_used(1001) || house_id_used(1002) || house_id_used(1003) ||
        g_house_count + 3 > MAX_HOUSES) {
        return;
    }

    /* House 1: Seaside Cottage (Rookgaard) */
    uint16_t idx1 = (uint16_t)g_house_count;
    House* h1 = &g_houses[g_house_count++];
    memset(h1, 0, sizeof(House));
    h1->id = 1001;
    strncpy(h1->name, "Seaside Cottage", sizeof(h1->name) - 1);
    h1->price = 500;
    h1->rent = 50;
    h1->exit_x = 32103;
    h1->exit_y = 32212;
    h1->exit_z = 7;
    h1->door_count = 1;
    h1->doors[0].x = 32104;
    h1->doors[0].y = 32212;
    h1->doors[0].z = 7;
    h1->doors[0].closed_id = ITEM_HOUSE_DOOR_CLOSED;
    h1->doors[0].open_id = ITEM_HOUSE_DOOR_OPEN;
    for (uint16_t x = 32104; x <= 32107; ++x) {
        for (uint16_t y = 32211; y <= 32213; ++y) {
            add_house_tile(h1, idx1, x, y, 7);
        }
    }

    /* House 2: Meadow Villa (Rookgaard) */
    uint16_t idx2 = (uint16_t)g_house_count;
    House* h2 = &g_houses[g_house_count++];
    memset(h2, 0, sizeof(House));
    h2->id = 1002;
    strncpy(h2->name, "Meadow Villa", sizeof(h2->name) - 1);
    h2->price = 1000;
    h2->rent = 100;
    h2->exit_x = 32095;
    h2->exit_y = 32212;
    h2->exit_z = 7;
    h2->door_count = 1;
    h2->doors[0].x = 32096;
    h2->doors[0].y = 32212;
    h2->doors[0].z = 7;
    h2->doors[0].closed_id = ITEM_HOUSE_DOOR_CLOSED;
    h2->doors[0].open_id = ITEM_HOUSE_DOOR_OPEN;
    for (uint16_t x = 32096; x <= 32099; ++x) {
        for (uint16_t y = 32211; y <= 32213; ++y) {
            add_house_tile(h2, idx2, x, y, 7);
        }
    }

    /* House 3: Harbour Haven (Rookgaard) */
    uint16_t idx3 = (uint16_t)g_house_count;
    House* h3 = &g_houses[g_house_count++];
    memset(h3, 0, sizeof(House));
    h3->id = 1003;
    strncpy(h3->name, "Harbour Haven", sizeof(h3->name) - 1);
    h3->price = 750;
    h3->rent = 75;
    h3->exit_x = 32095;
    h3->exit_y = 32216;
    h3->exit_z = 7;
    h3->door_count = 1;
    h3->doors[0].x = 32096;
    h3->doors[0].y = 32216;
    h3->doors[0].z = 7;
    h3->doors[0].closed_id = ITEM_HOUSE_DOOR_CLOSED;
    h3->doors[0].open_id = ITEM_HOUSE_DOOR_OPEN;
    for (uint16_t x = 32096; x <= 32099; ++x) {
        for (uint16_t y = 32215; y <= 32217; ++y) {
            add_house_tile(h3, idx3, x, y, 7);
        }
    }
}

static void load_realots_houses(const char* data_dir)
{
    if (!data_dir || !data_dir[0]) return;

    HouseAreaPrice areas[128];
    int area_count = 0;
    char path[256];
    snprintf(path, sizeof(path), "%s/dat/houseareas.dat", data_dir);
    FILE* af = fopen(path, "rb");
    if (af) {
        char line[256];
        while (fgets(line, sizeof(line), af)) {
            char* p = line;
            while (*p && isspace((unsigned char)*p)) ++p;
            if (strncmp(p, "Area", 4) == 0) {
                char* paren = strchr(p, '(');
                char* quote2 = paren ? strrchr(paren, '"') : 0;
                if (paren && quote2 && area_count < 128) {
                    unsigned aid = (unsigned)strtoul(paren + 1, 0, 10);
                    char* comma = strchr(quote2 + 1, ',');
                    unsigned sqm = comma ? (unsigned)strtoul(comma + 1, 0, 10) : 45u;
                    areas[area_count].area_id = (uint16_t)aid;
                    areas[area_count].sqm_price = (uint16_t)(sqm ? sqm : 45u);
                    ++area_count;
                }
            }
        }
        fclose(af);
    }

    snprintf(path, sizeof(path), "%s/dat/houses.dat", data_dir);
    FILE* hf = fopen(path, "rb");
    if (!hf) return;

    House* curr = 0;
    uint16_t curr_idx = 0;
    uint32_t curr_rent_offset = 0;
    uint16_t curr_area = 0;

    while (fgets(g_house_line_buf, 12288, hf)) {
        char* p = g_house_line_buf;
        while (*p && isspace((unsigned char)*p)) ++p;
        if (!*p || *p == '#') continue;

        if (strncmp(p, "ID", 2) == 0 && (isspace((unsigned char)p[2]) || p[2] == '=')) {
            char* eq = strchr(p, '=');
            if (eq && g_house_count < MAX_HOUSES) {
                curr_idx = (uint16_t)g_house_count;
                curr = &g_houses[g_house_count++];
                memset(curr, 0, sizeof(House));
                curr->id = (uint32_t)strtoul(eq + 1, 0, 10);
                curr_rent_offset = 0;
                curr_area = 0;
            }
        } else if (curr && strncmp(p, "Name", 4) == 0 && (isspace((unsigned char)p[4]) || p[4] == '=')) {
            char* eq = strchr(p, '=');
            if (eq) {
                char val[64];
                strncpy(val, eq + 1, sizeof(val) - 1);
                val[sizeof(val) - 1] = '\0';
                trim_string(val);
                strncpy(curr->name, val, sizeof(curr->name) - 1);
                curr->name[sizeof(curr->name) - 1] = '\0';
            }
        } else if (curr && strncmp(p, "RentOffset", 10) == 0) {
            char* eq = strchr(p, '=');
            if (eq) {
                curr_rent_offset = (uint32_t)strtoul(eq + 1, 0, 10);
            }
        } else if (curr && strncmp(p, "Area", 4) == 0 && (isspace((unsigned char)p[4]) || p[4] == '=')) {
            char* eq = strchr(p, '=');
            if (eq) {
                curr_area = (uint16_t)strtoul(eq + 1, 0, 10);
            }
        } else if (curr && strncmp(p, "Exit", 4) == 0 && (isspace((unsigned char)p[4]) || p[4] == '=')) {
            const char* br = strchr(p, '[');
            if (br) {
                char* e1 = 0;
                unsigned ex = (unsigned)strtoul(br + 1, &e1, 10);
                if (e1 && *e1 == ',') {
                    char* e2 = 0;
                    unsigned ey = (unsigned)strtoul(e1 + 1, &e2, 10);
                    if (e2 && *e2 == ',') {
                        char* e3 = 0;
                        unsigned ez = (unsigned)strtoul(e2 + 1, &e3, 10);
                        if (e3 && *e3 == ']') {
                            curr->exit_x = (uint16_t)ex;
                            curr->exit_y = (uint16_t)ey;
                            curr->exit_z = (uint8_t)ez;
                        }
                    }
                }
            }
        } else if (curr && strncmp(p, "Fields", 6) == 0) {
            const char* cur_br = strchr(p, '{');
            int best_dist = 999;
            uint16_t door_x = 0, door_y = 0;
            while (cur_br && (cur_br = strchr(cur_br, '[')) != 0) {
                char* e1 = 0;
                unsigned fx = (unsigned)strtoul(cur_br + 1, &e1, 10);
                if (e1 && *e1 == ',') {
                    char* e2 = 0;
                    unsigned fy = (unsigned)strtoul(e1 + 1, &e2, 10);
                    if (e2 && *e2 == ',') {
                        char* e3 = 0;
                        unsigned fz = (unsigned)strtoul(e2 + 1, &e3, 10);
                        if (e3 && *e3 == ']') {
                            add_house_tile(curr, curr_idx, (uint16_t)fx, (uint16_t)fy, (uint8_t)fz);
                            if ((uint8_t)fz == curr->exit_z) {
                                int dx = (int)fx - (int)curr->exit_x;
                                int dy = (int)fy - (int)curr->exit_y;
                                if (dx < 0) dx = -dx;
                                if (dy < 0) dy = -dy;
                                int dist = dx + dy;
                                if (dist > 0 && dist < best_dist) {
                                    best_dist = dist;
                                    door_x = (uint16_t)fx;
                                    door_y = (uint16_t)fy;
                                }
                            }
                            cur_br = e3 + 1;
                            continue;
                        }
                    }
                }
                ++cur_br;
            }
            if (door_x != 0 && curr->door_count < MAX_HOUSE_DOORS) {
                curr->doors[curr->door_count].x = door_x;
                curr->doors[curr->door_count].y = door_y;
                curr->doors[curr->door_count].z = curr->exit_z;
                curr->doors[curr->door_count].closed_id = 0;
                curr->doors[curr->door_count].open_id = 0;
                curr->door_count++;
            }
            uint16_t sqm_price = 45;
            for (int a = 0; a < area_count; ++a) {
                if (areas[a].area_id == curr_area) {
                    sqm_price = areas[a].sqm_price;
                    break;
                }
            }
            curr->rent = curr_rent_offset + (uint32_t)curr->tile_count * (uint32_t)sqm_price;
            curr->price = curr->rent;
        }
    }
    fclose(hf);
}

#if defined(ESP_PLATFORM)
struct HouseStaticDoorRecord {
    uint16_t x;
    uint16_t y;
    uint8_t  z;
    uint8_t  pad;
    uint16_t closed_id;
    uint16_t open_id;
};

struct HouseStaticRecord {
    uint32_t id;
    char     name[MAX_HOUSE_NAME_LEN];
    uint32_t price;
    uint32_t rent;
    uint16_t exit_x;
    uint16_t exit_y;
    uint8_t  exit_z;
    uint8_t  door_count;
    HouseStaticDoorRecord doors[MAX_HOUSE_DOORS];
    uint16_t tile_count;
    uint16_t min_x;
    uint16_t max_x;
    uint16_t min_y;
    uint16_t max_y;
    uint8_t  min_z;
    uint8_t  max_z;
};
#endif

void houses_init(const char* data_dir)
{
    houses_init_with_state(data_dir, data_dir);
}

void houses_init_with_state(const char* data_dir, const char* state_dir)
{
#if defined(ESP_PLATFORM)
    if (!g_houses) {
        g_houses = (House*)heap_caps_calloc(
            MAX_HOUSES, sizeof(House),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!g_houses) {
            g_houses = (House*)calloc(MAX_HOUSES, sizeof(House));
        }
    }
    if (!g_house_fields) {
        g_house_fields = (HouseFieldEntry*)heap_caps_calloc(
            MAX_HOUSE_FIELDS, sizeof(HouseFieldEntry),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!g_house_fields) {
            g_house_fields = (HouseFieldEntry*)calloc(MAX_HOUSE_FIELDS, sizeof(HouseFieldEntry));
        }
    }
    if (!g_house_line_buf) {
        g_house_line_buf = (char*)heap_caps_calloc(
            12288, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!g_house_line_buf) {
            g_house_line_buf = (char*)calloc(12288, 1);
        }
    }
    if (!g_houses || !g_house_fields || !g_house_line_buf) return;

    int loaded_from_cache = 0;
    char cache_path[256];
    cache_path[0] = '\0';
    if (data_dir && data_dir[0]) {
        snprintf(cache_path, sizeof(cache_path), "%s/houses_idx.bin", data_dir);
        FILE* cf = fopen(cache_path, "rb");
        if (cf) {
            setvbuf(cf, g_house_line_buf, _IOFBF, 12288);
            char magic[8];
            uint32_t h_count = 0, f_count = 0;
            if (fread(magic, 1, 8, cf) == 8 && memcmp(magic, "HSEIDX03", 8) == 0 &&
                fread(&h_count, sizeof(uint32_t), 1, cf) == 1 && h_count > 0 && h_count <= MAX_HOUSES &&
                fread(&f_count, sizeof(uint32_t), 1, cf) == 1 && f_count <= MAX_HOUSE_FIELDS &&
                fread(g_house_field_z_start, sizeof(uint32_t), 16, cf) == 16 &&
                fread(g_house_field_z_end, sizeof(uint32_t), 16, cf) == 16) {
                memset(g_houses, 0, sizeof(House) * h_count);
                int ok = 1;
                for (uint32_t i = 0; i < h_count; ++i) {
                    HouseStaticRecord rec;
                    if (fread(&rec, sizeof(rec), 1, cf) != 1) {
                        ok = 0;
                        break;
                    }
                    House* h = &g_houses[i];
                    h->id = rec.id;
                    memcpy(h->name, rec.name, MAX_HOUSE_NAME_LEN);
                    h->price = rec.price;
                    h->rent = rec.rent;
                    h->exit_x = rec.exit_x;
                    h->exit_y = rec.exit_y;
                    h->exit_z = rec.exit_z;
                    h->door_count = rec.door_count;
                    for (int d = 0; d < MAX_HOUSE_DOORS; ++d) {
                        h->doors[d].x = rec.doors[d].x;
                        h->doors[d].y = rec.doors[d].y;
                        h->doors[d].z = rec.doors[d].z;
                        h->doors[d].closed_id = rec.doors[d].closed_id;
                        h->doors[d].open_id = rec.doors[d].open_id;
                    }
                    h->tile_count = rec.tile_count;
                    h->min_x = rec.min_x;
                    h->max_x = rec.max_x;
                    h->min_y = rec.min_y;
                    h->max_y = rec.max_y;
                    h->min_z = rec.min_z;
                    h->max_z = rec.max_z;
                }
                if (ok && fread(g_house_fields, sizeof(HouseFieldEntry), f_count, cf) == f_count) {
                    g_house_count = (int)h_count;
                    g_house_field_count = f_count;
                    loaded_from_cache = 1;
                }
                g_houses_from_cache = loaded_from_cache;
            }
            fclose(cf);
        }
    }
    if (!loaded_from_cache) {
        g_house_count = 0;
        g_house_field_count = 0;
        load_realots_houses(data_dir);
        setup_default_houses();
        build_house_spatial_index();
        if (cache_path[0] && g_house_count > 0) {
            FILE* cf = fopen(cache_path, "wb");
            if (cf) {
                setvbuf(cf, g_house_line_buf, _IOFBF, 12288);
                uint32_t h_count = (uint32_t)g_house_count;
                uint32_t f_count = g_house_field_count;
                fwrite("HSEIDX03", 1, 8, cf);
                fwrite(&h_count, sizeof(uint32_t), 1, cf);
                fwrite(&f_count, sizeof(uint32_t), 1, cf);
                fwrite(g_house_field_z_start, sizeof(uint32_t), 16, cf);
                fwrite(g_house_field_z_end, sizeof(uint32_t), 16, cf);
                for (uint32_t i = 0; i < h_count; ++i) {
                    const House* h = &g_houses[i];
                    HouseStaticRecord rec;
                    memset(&rec, 0, sizeof(rec));
                    rec.id = h->id;
                    memcpy(rec.name, h->name, MAX_HOUSE_NAME_LEN);
                    rec.price = h->price;
                    rec.rent = h->rent;
                    rec.exit_x = h->exit_x;
                    rec.exit_y = h->exit_y;
                    rec.exit_z = h->exit_z;
                    rec.door_count = h->door_count;
                    for (int d = 0; d < MAX_HOUSE_DOORS; ++d) {
                        rec.doors[d].x = h->doors[d].x;
                        rec.doors[d].y = h->doors[d].y;
                        rec.doors[d].z = h->doors[d].z;
                        rec.doors[d].closed_id = h->doors[d].closed_id;
                        rec.doors[d].open_id = h->doors[d].open_id;
                    }
                    rec.tile_count = h->tile_count;
                    rec.min_x = h->min_x;
                    rec.max_x = h->max_x;
                    rec.min_y = h->min_y;
                    rec.max_y = h->max_y;
                    rec.min_z = h->min_z;
                    rec.max_z = h->max_z;
                    fwrite(&rec, sizeof(rec), 1, cf);
                }
                fwrite(g_house_fields, sizeof(HouseFieldEntry), f_count, cf);
                fclose(cf);
            }
        }
    }
#else
    g_house_count = 0;
    g_house_field_count = 0;
    load_realots_houses(data_dir);
    setup_default_houses();
    build_house_spatial_index();
#endif
    if (state_dir && state_dir[0]) {
        snprintf(g_owners_file, sizeof(g_owners_file), "%s/owners.dat", state_dir);
    } else {
        snprintf(g_owners_file, sizeof(g_owners_file), "data/owners.dat");
    }
    houses_load();
}

int houses_count(void)
{
    return g_house_count;
}

int houses_loaded_from_cache(void)
{
    return g_houses_from_cache;
}

House* house_get_by_index(int index)
{
    if (index < 0 || index >= g_house_count) return 0;
    return &g_houses[index];
}

House* house_find_by_id(uint32_t id)
{
    for (int i = 0; i < g_house_count; ++i) {
        if (g_houses[i].id == id) {
            return &g_houses[i];
        }
    }
    return 0;
}

House* house_find_by_tile(int x, int y, int z)
{
    if (z < 0 || z >= 16) return 0;
    uint16_t ux = (uint16_t)x;
    uint16_t uy = (uint16_t)y;
    uint32_t lo = g_house_field_z_start[z];
    uint32_t hi = g_house_field_z_end[z];
    while (lo < hi) {
        uint32_t mid = (lo + hi) >> 1;
        const HouseFieldEntry* fe = &g_house_fields[mid];
        if (fe->x < ux || (fe->x == ux && fe->y < uy)) {
            lo = mid + 1;
        } else if (fe->x > ux || (fe->x == ux && fe->y > uy)) {
            hi = mid;
        } else {
            return &g_houses[fe->house_index];
        }
    }
    return 0;
}

House* house_find_by_door(int x, int y, int z, int* door_index)
{
    House* th = house_find_by_tile(x, y, z);
    if (th) {
        for (uint8_t d = 0; d < th->door_count; ++d) {
            if (th->doors[d].x == (uint16_t)x &&
                th->doors[d].y == (uint16_t)y &&
                th->doors[d].z == (uint8_t)z) {
                if (door_index) *door_index = (int)d;
                return th;
            }
        }
    }
    /* Check Rookgaard starter houses (indices 0..2) */
    int limit = g_house_count < 3 ? g_house_count : 3;
    for (int i = 0; i < limit; ++i) {
        House* h = &g_houses[i];
        for (uint8_t d = 0; d < h->door_count; ++d) {
            if (h->doors[d].x == (uint16_t)x &&
                h->doors[d].y == (uint16_t)y &&
                h->doors[d].z == (uint8_t)z) {
                if (door_index) *door_index = (int)d;
                return h;
            }
        }
    }
    return 0;
}

House* house_find_facing(int player_x, int player_y, int player_z, uint8_t player_dir)
{
    int dx = 0, dy = 0;
    if (player_dir == 0) dy = -1;      /* North */
    else if (player_dir == 1) dx = 1;  /* East */
    else if (player_dir == 2) dy = 1;  /* South */
    else if (player_dir == 3) dx = -1; /* West */

    int door_idx = -1;
    House* h = house_find_by_door(player_x + dx, player_y + dy, player_z, &door_idx);
    if (h) return h;

    h = house_find_by_tile(player_x + dx, player_y + dy, player_z);
    if (h) return h;

    for (int i = 0; i < g_house_count; ++i) {
        if (g_houses[i].exit_x == (uint16_t)player_x &&
            g_houses[i].exit_y == (uint16_t)player_y &&
            g_houses[i].exit_z == (uint8_t)player_z) {
            return &g_houses[i];
        }
    }

    return house_find_by_tile(player_x, player_y, player_z);
}

int house_is_tile_inside(int x, int y, int z)
{
    return house_find_by_tile(x, y, z) != 0;
}

int house_is_owner(const House* h, const char* player_name)
{
    if (!h || !player_name || !h->owner[0]) return 0;
    return name_equals_ci(h->owner, player_name);
}

int house_is_subowner(const House* h, const char* player_name)
{
    if (!h || !player_name) return 0;
    if (house_is_owner(h, player_name)) return 1;
    for (uint8_t i = 0; i < h->subowner_count; ++i) {
        if (name_equals_ci(h->subowners[i], player_name)) {
            return 1;
        }
    }
    return 0;
}

int house_is_guest(const House* h, const char* player_name)
{
    if (!h || !player_name) return 0;
    if (house_is_subowner(h, player_name)) return 1;
    for (uint8_t i = 0; i < h->guest_count; ++i) {
        if (strcmp(h->guests[i], "*") == 0 || name_equals_ci(h->guests[i], player_name)) {
            return 1;
        }
    }
    return 0;
}

int house_can_open_door(const House* h, int door_idx, const char* player_name)
{
    if (!h || !player_name) return 0;
    if (house_is_subowner(h, player_name)) return 1;

    if (door_idx >= 0 && door_idx < h->door_count) {
        const char* allowed = h->doors[door_idx].allowed_names;
        if (allowed && allowed[0]) {
            char buf[MAX_DOOR_TEXT_LEN];
            strncpy(buf, allowed, sizeof(buf) - 1);
            buf[sizeof(buf) - 1] = '\0';
            char* tok = strtok(buf, ",\n\r");
            while (tok) {
                trim_string(tok);
                if (strcmp(tok, "*") == 0 || name_equals_ci(tok, player_name)) {
                    return 1;
                }
                tok = strtok(0, ",\n\r");
            }
            return 0;
        }
    }

    return house_is_guest(h, player_name);
}

int house_buy(House* h, const char* player_name)
{
    if (!h || !player_name || !player_name[0]) return 0;
    if (h->owner[0] != '\0') return 0;
    strncpy(h->owner, player_name, sizeof(h->owner) - 1);
    h->owner[sizeof(h->owner) - 1] = '\0';
    houses_save();
    return 1;
}

int house_transfer(House* h, const char* current_owner, const char* new_owner)
{
    if (!h || !current_owner || !new_owner || !new_owner[0]) return 0;
    if (!house_is_owner(h, current_owner)) return 0;
    strncpy(h->owner, new_owner, sizeof(h->owner) - 1);
    h->owner[sizeof(h->owner) - 1] = '\0';
    houses_save();
    return 1;
}

int house_leave(House* h, const char* current_owner)
{
    if (!h || !current_owner) return 0;
    if (!house_is_owner(h, current_owner)) return 0;
    h->owner[0] = '\0';
    h->guest_count = 0;
    h->subowner_count = 0;
    for (uint8_t d = 0; d < h->door_count; ++d) {
        h->doors[d].allowed_names[0] = '\0';
    }
    houses_save();
    return 1;
}

static void parse_name_list(const char* src, char dst[][MAX_HOUSE_OWNER_LEN],
                            uint8_t* out_count, uint8_t max_count)
{
    if (!out_count) return;
    *out_count = 0;
    if (!src || !src[0]) return;
    char buf[MAX_DOOR_TEXT_LEN];
    strncpy(buf, src, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    char* tok = strtok(buf, ",\n\r");
    while (tok && *out_count < max_count) {
        trim_string(tok);
        if (tok[0]) {
            strncpy(dst[*out_count], tok, MAX_HOUSE_OWNER_LEN - 1);
            dst[*out_count][MAX_HOUSE_OWNER_LEN - 1] = '\0';
            (*out_count)++;
        }
        tok = strtok(0, ",\n\r");
    }
}

static void format_name_list(const char src[][MAX_HOUSE_OWNER_LEN], uint8_t count,
                             char* out_buf, size_t out_cap)
{
    if (!out_buf || out_cap == 0) return;
    out_buf[0] = '\0';
    size_t pos = 0;
    for (uint8_t i = 0; i < count && pos + 2 < out_cap; ++i) {
        int n = snprintf(out_buf + pos, out_cap - pos, "%s%s",
                         i > 0 ? "\n" : "", src[i]);
        if (n <= 0) break;
        size_t adv = (size_t)n;
        pos = (pos + adv < out_cap) ? (pos + adv) : (out_cap - 1);
    }
}

static int house_set_door_string_no_save(House* h, int door_idx, const char* door_names)
{
    if (!h || door_idx < 0 || door_idx >= h->door_count) return 0;
    if (!door_names) {
        h->doors[door_idx].allowed_names[0] = '\0';
    } else {
        snprintf(h->doors[door_idx].allowed_names, sizeof(h->doors[door_idx].allowed_names), "%s", door_names);
    }
    return 1;
}

int house_set_guests_string(House* h, const char* guest_names)
{
    if (!h) return 0;
    parse_name_list(guest_names, h->guests, &h->guest_count, MAX_HOUSE_GUESTS);
    houses_save();
    return 1;
}

int house_set_subowners_string(House* h, const char* subowner_names)
{
    if (!h) return 0;
    parse_name_list(subowner_names, h->subowners, &h->subowner_count, MAX_HOUSE_SUBOWNERS);
    houses_save();
    return 1;
}

int house_set_door_string(House* h, int door_idx, const char* door_names)
{
    if (!house_set_door_string_no_save(h, door_idx, door_names)) return 0;
    houses_save();
    return 1;
}

void house_get_guests_string(const House* h, char* out_buf, size_t out_cap)
{
    if (!h) {
        if (out_buf && out_cap > 0) out_buf[0] = '\0';
        return;
    }
    format_name_list(h->guests, h->guest_count, out_buf, out_cap);
}

void house_get_subowners_string(const House* h, char* out_buf, size_t out_cap)
{
    if (!h) {
        if (out_buf && out_cap > 0) out_buf[0] = '\0';
        return;
    }
    format_name_list(h->subowners, h->subowner_count, out_buf, out_cap);
}

void house_get_door_string(const House* h, int door_idx, char* out_buf, size_t out_cap)
{
    if (!out_buf || out_cap == 0) return;
    out_buf[0] = '\0';
    if (!h || door_idx < 0 || door_idx >= h->door_count) return;
    strncpy(out_buf, h->doors[door_idx].allowed_names, out_cap - 1);
    out_buf[out_cap - 1] = '\0';
}

int houses_save(void)
{
    if (!g_owners_file[0]) return 0;
    FILE* f = fopen(g_owners_file, "w");
    if (!f) return 0;
#if defined(ESP_PLATFORM)
    if (g_house_line_buf) {
        setvbuf(f, g_house_line_buf, _IOFBF, 12288);
    }
#endif

    for (int i = 0; i < g_house_count; ++i) {
        const House* h = &g_houses[i];
        if (i >= 3 && !h->owner[0] && h->guest_count == 0 && h->subowner_count == 0) {
            continue;
        }
        fprintf(f, "ID = %u\n", (unsigned)h->id);
        fprintf(f, "Owner = \"%s\"\n", h->owner);
        fprintf(f, "PaidUntil = %u\n", (unsigned)h->paid_until);

        fprintf(f, "Guests = {");
        for (uint8_t g = 0; g < h->guest_count; ++g) {
            fprintf(f, "%s\"%s\"", g > 0 ? "," : "", h->guests[g]);
        }
        fprintf(f, "}\n");

        fprintf(f, "Subowners = {");
        for (uint8_t s = 0; s < h->subowner_count; ++s) {
            fprintf(f, "%s\"%s\"", s > 0 ? "," : "", h->subowners[s]);
        }
        fprintf(f, "}\n");

        for (uint8_t d = 0; d < h->door_count; ++d) {
            if (h->doors[d].allowed_names[0]) {
                fprintf(f, "Door_%u = \"%s\"\n", (unsigned)d, h->doors[d].allowed_names);
            }
        }
        fprintf(f, "\n");
    }

    fclose(f);
    return 1;
}

int houses_load(void)
{
    if (!g_owners_file[0]) return 0;
    FILE* f = fopen(g_owners_file, "r");
    if (!f) return 0;
#if defined(ESP_PLATFORM)
    if (g_house_line_buf) {
        setvbuf(f, g_house_line_buf, _IOFBF, 12288);
    }
#endif

    char line[512];
    House* curr = 0;

    while (fgets(line, sizeof(line), f)) {
        char* p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p || *p == '#') continue;

        if (strncmp(p, "ID", 2) == 0) {
            char* eq = strchr(p, '=');
            if (eq) {
                uint32_t id = (uint32_t)strtoul(eq + 1, 0, 10);
                curr = house_find_by_id(id);
            }
        } else if (curr && strncmp(p, "Owner", 5) == 0) {
            char* eq = strchr(p, '=');
            if (eq) {
                char val[MAX_HOUSE_OWNER_LEN];
                strncpy(val, eq + 1, sizeof(val) - 1);
                val[sizeof(val) - 1] = '\0';
                trim_string(val);
                strncpy(curr->owner, val, sizeof(curr->owner) - 1);
                curr->owner[sizeof(curr->owner) - 1] = '\0';
            }
        } else if (curr && strncmp(p, "PaidUntil", 9) == 0) {
            char* eq = strchr(p, '=');
            if (eq) {
                curr->paid_until = (uint32_t)strtoul(eq + 1, 0, 10);
            }
        } else if (curr && strncmp(p, "Guests", 6) == 0) {
            char* ob = strchr(p, '{');
            char* cb = strchr(p, '}');
            if (ob && cb && cb > ob) {
                *cb = '\0';
                parse_name_list(ob + 1, curr->guests, &curr->guest_count, MAX_HOUSE_GUESTS);
            }
        } else if (curr && strncmp(p, "Subowners", 9) == 0) {
            char* ob = strchr(p, '{');
            char* cb = strchr(p, '}');
            if (ob && cb && cb > ob) {
                *cb = '\0';
                parse_name_list(ob + 1, curr->subowners, &curr->subowner_count, MAX_HOUSE_SUBOWNERS);
            }
        } else if (curr && strncmp(p, "Door_", 5) == 0) {
            int d_idx = atoi(p + 5);
            char* eq = strchr(p, '=');
            if (eq) {
                char val[MAX_DOOR_TEXT_LEN];
                strncpy(val, eq + 1, sizeof(val) - 1);
                val[sizeof(val) - 1] = '\0';
                trim_string(val);
                house_set_door_string_no_save(curr, d_idx, val);
            }
        }
    }

    fclose(f);
    return 1;
}
