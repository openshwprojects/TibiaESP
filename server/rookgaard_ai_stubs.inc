/*
 * rookgaard_ai_stubs.inc - ENABLE_AI 0 replacement for rookgaard_ai.inc.
 *
 * Included at the end of game_session.cpp instead of rookgaard_ai.inc when
 * the AI is disabled (the ESP32 build, see config.h). There are no persistent
 * AI players and no AI director; the fast-path helpers the ordinary walking
 * and monster code calls answer "unknown" so that code takes its normal path.
 * /spawnbot player bots live in game_session.cpp and keep working.
 */

/* ---- session classification ------------------------------------------- */

static int is_ephemeral_bot(const GameSession* s)
{
    return s && s->is_bot && s->player_index >= ACCOUNT_COUNT;
}

static int is_persistent_ai_player(const GameSession* s)
{
    return s && s->is_bot && s->player_index < ACCOUNT_COUNT;
}

/* ---- fast-path helpers used by the walking and monster code ------------ */

static int rook_tile_is_safe_walk(const GameSession* bot, int x, int y, int z,
                                  int allow_collision)
{
    (void)bot; (void)x; (void)y; (void)z; (void)allow_collision;
    return 0;
}

/* -1 = no cached answer, the caller walks the line itself. */
static int ai_has_clear_los_fast(const GameWorld* world, int x0, int y0,
                                 int x1, int y1, int z)
{
    (void)world; (void)x0; (void)y0; (void)x1; (void)y1; (void)z;
    return -1;
}

/* No NPC bloom filter: any NPC in the world means "check the NPC list". */
static int ai_tile_may_have_npc(const GameWorld* world, int x, int y, int z)
{
    (void)x; (void)y;
    return world && world->npc_count != 0u && (unsigned)z < 16u;
}

static int ai_window_may_have_npc(const GameWorld* world, int z,
                                  int min_x, int min_y, int max_x, int max_y)
{
    (void)min_x; (void)min_y; (void)max_x; (void)max_y;
    return world && world->npc_count != 0u && (unsigned)z < 16u;
}

/* 0 = no walk window, the monster code checks tiles one by one. */
static int ai_init_monster_cwalk_win(const GameWorld* world, int mx, int my,
                                     uint8_t z, int* out_base_cx,
                                     int* out_base_cy,
                                     const uint32_t* out_rows[4],
                                     int allow_cold)
{
    (void)world; (void)mx; (void)my; (void)z; (void)out_base_cx;
    (void)out_base_cy; (void)out_rows; (void)allow_cold;
    return 0;
}

/* Same answers as the non-bitboard path of rookgaard_ai.inc, served from
 * static_tile_cache.inc. */
static uint8_t rook_get_static_tile_xflags_fwd(const GameWorld* world,
                                               int x, int y, int z)
{
    return rook_get_static_tile_entry(world, x, y, z)->xflags;
}

static void rook_query_static_step_tile_fwd(const GameWorld* world,
                                            int ox, int oy,
                                            int x, int y, int z,
                                            uint8_t* out_xflags,
                                            uint16_t* out_speed,
                                            uint8_t* out_step_meta)
{
    (void)ox;
    (void)oy;
    RookStaticTileCacheEntry* e = rook_get_static_tile_entry(world, x, y, z);
    *out_xflags = e->xflags;
    *out_speed = s_rook_tile_speed[e - s_rook_tile_cache];
    *out_step_meta = 0x0Cu; /* check sep + col + PZ normally */
}

static int rook_try_get_cached_money_fwd(const GameSession* s,
                                         uint32_t* out_money)
{
    (void)s; (void)out_money;
    return 0;
}

static int rook_local_step_towards(const GameSession* bot, int tx, int ty,
                                   uint8_t arrive_range,
                                   int allow_collision_on_goal,
                                   uint8_t* out_dir)
{
    (void)bot; (void)tx; (void)ty; (void)arrive_range;
    (void)allow_collision_on_goal; (void)out_dir;
    return 0;
}

static void ai_prefetch_session_runtime(uint16_t slot)
{
    (void)slot;
}

/* ---- persistent AI players and director events ------------------------ */

static void process_persistent_rook_ai(GameSession* bot, uint32_t now)
{
    (void)bot; (void)now;
}

static void logout_persistent_ai_player(GameSession* bot)
{
    (void)bot;
}

static void ai_director_on_bot_death(uint16_t player_index, uint16_t death_x,
                                     uint16_t death_y, uint8_t death_z,
                                     int was_pvp_death, uint32_t now)
{
    (void)player_index; (void)death_x; (void)death_y; (void)death_z;
    (void)was_pvp_death; (void)now;
}

static void ai_director_on_raid_started(GameWorld* world, const char* raid_name,
                                        uint16_t cx, uint16_t cy, uint8_t cz,
                                        uint32_t now)
{
    (void)world; (void)raid_name; (void)cx; (void)cy; (void)cz; (void)now;
}

static void ai_director_on_boss_killed(GameSession* killer,
                                       const char* monster_name, uint32_t now)
{
    (void)killer; (void)monster_name; (void)now;
}

static void ai_director_on_player_attack_monster(GameSession* attacker,
                                                 Monster* monster, uint32_t now)
{
    (void)attacker; (void)monster; (void)now;
}

static void ai_director_on_heard_speech(GameSession* speaker, uint8_t talk_type,
                                        uint16_t channel_id,
                                        const char* receiver_name,
                                        const char* text, uint32_t now)
{
    (void)speaker; (void)talk_type; (void)channel_id; (void)receiver_name;
    (void)text; (void)now;
}

static void ai_director_on_player_level_up(GameSession* player,
                                           uint16_t old_level,
                                           uint16_t new_level, uint32_t now)
{
    (void)player; (void)old_level; (void)new_level; (void)now;
}

static void ai_director_on_player_skill_up(GameSession* player, uint8_t skill,
                                           uint8_t old_level, uint8_t new_level,
                                           uint32_t now)
{
    (void)player; (void)skill; (void)old_level; (void)new_level; (void)now;
}

static void ai_director_on_pvp_kill(GameSession* attacker, GameSession* victim,
                                    int justified, uint16_t death_x,
                                    uint16_t death_y, uint8_t death_z,
                                    uint32_t now)
{
    (void)attacker; (void)victim; (void)justified; (void)death_x;
    (void)death_y; (void)death_z; (void)now;
}

static void ai_director_on_trade_completed(GameSession* a, GameSession* b,
                                           uint32_t now)
{
    (void)a; (void)b; (void)now;
}

static void ai_director_on_admin_update(GameSession* online)
{
    (void)online;
}

static GameSession* ai_director_ensure_bot_online_for_admin(GameWorld* world,
                                                            int player_index)
{
    (void)world; (void)player_index;
    return 0;
}

/* 0 = not an AI command, the normal slash handler continues. */
static int handle_ai_director_slash(GameSession* s, const char* text)
{
    (void)s; (void)text;
    return 0;
}

/* Nothing to test without the AI: report success. */
static int ai_virtual_tiny_world_selftest(GameWorld* world,
                                          GameSession* sessions,
                                          uint16_t session_count)
{
    (void)world; (void)sessions; (void)session_count;
    return 1;
}

/* ---- public director API (rookgaard_ai.h) ----------------------------- */

void ai_director_init(const char* state_root)
{
    (void)state_root;
}

void ai_director_enable_rookgaard_defaults(GameWorld* world, int save_cfg)
{
    (void)world; (void)save_cfg;
}

int ai_director_fresh_wipe_world(GameWorld* world, uint32_t now_ms)
{
    (void)world; (void)now_ms;
    return 0;
}

int ai_director_fresh_wipe_world_ex(GameWorld* world, uint32_t now_ms,
                                    int save_initial_chars)
{
    (void)world; (void)now_ms; (void)save_initial_chars;
    return 0;
}

int ai_director_apply_preset(GameWorld* world, const char* mode,
                             const char* city, uint32_t now_ms)
{
    (void)world; (void)mode; (void)city; (void)now_ms;
    return 0;
}

int ai_director_save_state(const GameWorld* world)
{
    (void)world;
    return 1;
}

void ai_director_freeze_shutdown_state(const GameWorld* world)
{
    (void)world;
}

int ai_director_load_and_restore(GameWorld* world, uint32_t now_ms)
{
    (void)world; (void)now_ms;
    return 0;
}

void ai_director_get_config(AiDirectorConfig* out_cfg)
{
    if (!out_cfg) return;
    memset(out_cfg, 0, sizeof(*out_cfg));
    out_cfg->target_online = (uint16_t)MAX_PERSISTENT_AI_PLAYERS;
    out_cfg->join_interval_sec = 60u;
    out_cfg->city_logout_enabled = 1u;
    out_cfg->allow_oracle_mainland = 1u;
}

void ai_director_set_config(GameWorld* world, const AiDirectorConfig* cfg,
                            uint32_t now_ms)
{
    (void)world; (void)cfg; (void)now_ms;
}

void ai_director_get_stats(AiTelemetryStats* out_stats)
{
    if (out_stats) memset(out_stats, 0, sizeof(*out_stats));
}

int ai_director_spawn_next_now(GameWorld* world, uint32_t now_ms)
{
    (void)world; (void)now_ms;
    return 0;
}

int ai_director_rook_newbie_kit_enabled(void)
{
    return 0;
}

void ai_director_tick(GameWorld* world, uint32_t now_ms)
{
    (void)world; (void)now_ms;
}

int ai_director_timeout_ms(uint32_t now_ms)
{
    (void)now_ms;
    return 1000;
}

uint32_t ai_director_next_join_remaining_sec(uint32_t now_ms)
{
    (void)now_ms;
    return 0u;
}

int ai_director_online_count(const GameWorld* world)
{
    (void)world;
    return 0;
}

int ai_director_get_roster(const GameWorld* world,
                           AiPlayerTelemetry* out_entries, int max_entries)
{
    (void)world; (void)out_entries; (void)max_entries;
    return 0;
}

const char* ai_director_goal_name(uint8_t goal)
{
    (void)goal;
    return "Offline";
}

const char* ai_director_player_goal_label(const GameSession* s)
{
    if (!s || !s->logged_in) return "Offline";
    if (!s->is_bot) return "Human";
    return "Player Bot";
}

void ai_chat_set_llm_callback(AiLlmHookFn fn)
{
    (void)fn;
}

int ai_chat_poll_llm_requests(AiLlmChatRequest* out_reqs, int max_reqs)
{
    (void)out_reqs; (void)max_reqs;
    return 0;
}

int ai_chat_submit_llm_reply(uint32_t request_id, const char* bot_name,
                             const char* reply_text)
{
    (void)request_id; (void)bot_name; (void)reply_text;
    return 0;
}

/* ---- world snapshots (live in rookgaard_ai.inc with the AI) ------------ */

int game_world_live_reload(GameWorld* world)
{
    (void)world;
    return 0;
}

int game_world_snapshot_save(GameWorld* world, const char* snapshot_name)
{
    (void)world; (void)snapshot_name;
    return 0;
}

int game_world_snapshot_restore(GameWorld* world, const char* snapshot_name)
{
    (void)world; (void)snapshot_name;
    return 0;
}

int game_world_snapshot_list(char out_names[][48], int max_snapshots)
{
    (void)out_names; (void)max_snapshots;
    return 0;
}
