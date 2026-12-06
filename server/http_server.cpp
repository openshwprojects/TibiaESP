/*
 * http_server.cpp - Embedded HTTP web dashboard and monitoring server.
 *
 * Lightweight, non-blocking, zero-allocation HTTP server for ESP32 and PC.
 */
#include "http_server.h"
#include "config.h"
#include "player_store.h"
#include "houses.h"
#include "perf.h"
#include "rookgaard_ai.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#if defined(ARDUINO) || defined(ESP32)
#include <Arduino.h>
#include <WiFi.h>
#include <esp_system.h>
#endif

/* Embedded HTML/CSS Dashboard 2.0 */
static const char s_dashboard_html[] =
"<!DOCTYPE html>\n"
"<html lang=\"en\">\n"
"<head>\n"
"<meta charset=\"UTF-8\">\n"
"<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
"<title>TibiaESP Dashboard 2.0</title>\n"
"<style>\n"
"* { box-sizing: border-box; margin: 0; padding: 0; }\n"
"body { background: #12151a; color: #d0d7de; font-family: -apple-system, BlinkMacSystemFont, \"Segoe UI\", Roboto, monospace; padding: 20px; }\n"
".container { max-width: 1120px; margin: 0 auto; }\n"
"header { display: flex; align-items: center; justify-content: space-between; border-bottom: 2px solid #28303d; padding-bottom: 15px; margin-bottom: 25px; }\n"
"h1 { color: #f0c040; font-size: 24px; letter-spacing: 1px; }\n"
".badge { display: inline-flex; align-items: center; background: #1b382b; color: #4ade80; padding: 5px 12px; border-radius: 12px; font-size: 13px; font-weight: bold; border: 1px solid #235d3d; }\n"
".badge::before { content: \"\"; width: 8px; height: 8px; background: #4ade80; border-radius: 50%; display: inline-block; margin-right: 8px; box-shadow: 0 0 8px #4ade80; }\n"
".grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(145px, 1fr)); gap: 12px; margin-bottom: 22px; }\n"
".card { background: #1a202c; border: 1px solid #2d3748; border-radius: 8px; padding: 14px; }\n"
".card-title { font-size: 11px; color: #8b949e; text-transform: uppercase; margin-bottom: 6px; }\n"
".card-val { font-size: 19px; font-weight: bold; color: #ffffff; }\n"
".section { background: #1a202c; border: 1px solid #2d3748; border-radius: 8px; padding: 20px; margin-bottom: 22px; }\n"
".sec-head { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 10px; border-bottom: 1px solid #2d3748; padding-bottom: 8px; margin-bottom: 14px; }\n"
"h2 { font-size: 18px; color: #e2e8f0; border-bottom: 1px solid #2d3748; padding-bottom: 8px; margin-bottom: 15px; }\n"
".sec-head h2 { border-bottom: none; padding-bottom: 0; margin-bottom: 0; }\n"
"table { width: 100%; border-collapse: collapse; margin-top: 8px; }\n"
"th, td { text-align: left; padding: 8px 10px; border-bottom: 1px solid #2d3748; font-size: 13px; }\n"
"th { color: #8b949e; font-weight: 600; position: sticky; top: 0; background: #1a202c; }\n"
"tr:hover { background: #222938; }\n"
".bar-wrap { background: #2d3748; border-radius: 4px; height: 8px; width: 64px; overflow: hidden; display: inline-block; vertical-align: middle; margin-right: 6px; }\n"
".bar-hp { background: #22c55e; height: 100%; }\n"
".bar-mana { background: #3b82f6; height: 100%; }\n"
".form-row { display: flex; flex-wrap: wrap; gap: 10px; margin-top: 10px; align-items: flex-end; }\n"
".field { display: flex; flex-direction: column; flex: 1; min-width: 125px; gap: 4px; }\n"
".field label { font-size: 11px; color: #8b949e; text-transform: uppercase; }\n"
"input[type=\"text\"], input[type=\"number\"], select { flex: 1; min-width: 110px; background: #0f1319; border: 1px solid #2d3748; color: #fff; padding: 9px 11px; border-radius: 6px; font-size: 13px; }\n"
"input:focus, select:focus { outline: none; border-color: #f0c040; }\n"
"button { background: #f0c040; color: #000; font-weight: bold; border: none; padding: 9px 16px; border-radius: 6px; cursor: pointer; transition: background 0.2s; font-size: 13px; }\n"
"button:hover { background: #ffd768; }\n"
".btn-sm { padding: 5px 11px; font-size: 12px; }\n"
".btn-sec { background: #2d3748; color: #e2e8f0; border: 1px solid #4a5568; }\n"
".btn-sec:hover { background: #3b475c; }\n"
".btn-cyan { background: #0284c7; color: #fff; }\n"
".btn-cyan:hover { background: #0ea5e9; }\n"
".btn-save { background: #3b82f6; color: #fff; }\n"
".btn-save:hover { background: #60a5fa; }\n"
".btn-raid { background: #dc2626; color: #fff; }\n"
".btn-raid:hover { background: #ef4444; }\n"
".toast { margin-top: 10px; font-size: 13px; display: none; padding: 8px 12px; border-radius: 6px; }\n"
".toast-success { background: #1b382b; color: #4ade80; border: 1px solid #235d3d; }\n"
".voc-badge { padding: 2px 7px; border-radius: 4px; font-size: 11px; font-weight: 600; background: #2d3748; color: #f0c040; }\n"
".pill { display: inline-block; padding: 3px 9px; border-radius: 999px; font-size: 11px; font-weight: 700; }\n"
".pill-human { background: #1b382b; color: #4ade80; border: 1px solid #235d3d; }\n"
".pill-ai { background: #0c2d48; color: #38bdf8; border: 1px solid #0284c7; }\n"
".pill-off { background: #1f242d; color: #6e7681; border: 1px solid #30363d; }\n"
".pill-warn { background: #3b2314; color: #fb923c; border: 1px solid #9a3412; }\n"
".pill-heal { background: #3b1822; color: #f87171; border: 1px solid #991b1b; }\n"
".pill-shop { background: #362c12; color: #facc15; border: 1px solid #854d0e; }\n"
".pill-city { background: #291d3d; color: #c084fc; border: 1px solid #6b21a8; }\n"
".pill-rook { background: #16302b; color: #2dd4bf; border: 1px solid #0d9488; }\n"
".mini-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(145px, 1fr)); gap: 8px; margin: 12px 0 8px 0; }\n"
".mini-card { background: #0d1320; border: 1px solid #263245; border-radius: 6px; padding: 8px 10px; }\n"
".mini-lbl { color: #8b949e; font-size: 10px; text-transform: uppercase; letter-spacing: 0.4px; }\n"
".mini-val { color: #e2e8f0; font-size: 14px; font-weight: 700; margin-top: 2px; }\n"
"#world-radar { width: 100%; height: 260px; background: #0b111e; border: 1px solid #2d3748; border-radius: 6px; display: block; }\n"
".roster-scroll { max-height: 360px; overflow-y: auto; overflow-x: auto; border: 1px solid #2d3748; border-radius: 6px; margin-top: 12px; }\n"
"</style>\n"
"</head>\n"
"<body>\n"
"<div class=\"container\">\n"
"  <header>\n"
"    <div>\n"
"      <h1>TibiaESP Server Dashboard 2.0</h1>\n"
"      <small style=\"color:#8b949e\">Tibia 7.72 Classic MMORPG Engine &bull; RealOTS Full World AI (Rookgaard &rarr; Oracle &rarr; Mainland)</small>\n"
"    </div>\n"
"    <div class=\"badge\">ONLINE</div>\n"
"  </header>\n"
"  <div class=\"grid\">\n"
"    <div class=\"card\"><div class=\"card-title\">Platform</div><div class=\"card-val\" id=\"val-platform\">Loading...</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Uptime</div><div class=\"card-val\" id=\"val-uptime\">0s</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Players Online</div><div class=\"card-val\" id=\"val-players\">0 / 1040</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">World AI</div><div class=\"card-val\" id=\"val-ai\">0 / 1000</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Active Monsters</div><div class=\"card-val\" id=\"val-monsters\">0 / 2048</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Spawn Homes</div><div class=\"card-val\" id=\"val-spawns\">0</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Houses</div><div class=\"card-val\" id=\"val-houses\">0 / 0</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Memory</div><div class=\"card-val\" id=\"val-memory\">N/A</div></div>\n"
"  </div>\n"
"  <div class=\"section\">\n"
"    <div class=\"sec-head\">\n"
"      <h2>Live World Radar</h2>\n"
"      <div>\n"
"        <span style=\"font-size:12px;color:#8b949e;margin-right:10px\"><span style=\"color:#4ade80\">&#9679;</span> Human &nbsp;<span style=\"color:#38bdf8\">&#9679;</span> AI Adventurer</span>\n"
"        <button type=\"button\" class=\"btn-sec btn-sm\" id=\"btn-radar-mode\" onclick=\"toggleRadarMode()\">Switch to Rookgaard Zoom</button>\n"
"      </div>\n"
"    </div>\n"
"    <canvas id=\"world-radar\" width=\"1040\" height=\"260\"></canvas>\n"
"  </div>\n"
"  <div class=\"section\">\n"
"    <h2>Online Players</h2>\n"
"    <div style=\"overflow-x:auto\">\n"
"      <table>\n"
"        <thead>\n"
"          <tr><th>Name</th><th>Role / Layer-2 Goal</th><th>Level</th><th>Vocation</th><th>Health</th><th>Mana</th><th>Bank</th><th>Position (X, Y, Z)</th></tr>\n"
"        </thead>\n"
"        <tbody id=\"player-table\">\n"
"          <tr><td colspan=\"8\" style=\"text-align:center;color:#8b949e\">No players online</td></tr>\n"
"        </tbody>\n"
"      </table>\n"
"    </div>\n"
"  </div>\n"
"  <div class=\"section\">\n"
"    <div class=\"sec-head\">\n"
"      <h2>Rookgaard AI Meta-Controller &amp; Mainland World Director</h2>\n"
"      <div style=\"display:flex;gap:8px;align-items:center;flex-wrap:wrap\">\n"
"        <span class=\"pill pill-off\" id=\"ai-pill-state\">PAUSED</span>\n"
"        <span class=\"pill pill-ai\" id=\"ai-pill-pop\">AI Online: 0 / 0</span>\n"
"        <span class=\"pill pill-rook\" id=\"ai-pill-world\">Rook: 0 | Mainland: 0 | Rookstayers: 0</span>\n"
"        <span class=\"pill pill-city\" id=\"ai-pill-next\">Next Temple Join: --</span>\n"
"        <span class=\"pill pill-shop\" id=\"ai-pill-speed\">Sim Speed: 1x</span>\n"
"        <span class=\"pill pill-off\" id=\"ai-pill-llm\">LLM Bridge: 0 / 0</span>\n"
"      </div>\n"
"    </div>\n"
"    <p style=\"color:#8b949e;font-size:13px;margin-bottom:10px\">Persistent Lv.1 Temple-start AI adventurers (PvE) with FIFO NPC queues, floor loot pickup, &quot;mine&quot; mob claiming, non-LLM + async LLM chat, Trade #5 / YELL / 0x7D Safe Trade, roaming, Lv.8 Oracle graduation (6.7% Rookstayers), and Thais/Carlin/Venore vocation gameplay.</p>\n"
"    <form id=\"ai-config-form\">\n"
"      <div class=\"form-row\">\n"
"        <div class=\"field\"><label>AI Director</label><select id=\"ai-enabled\"><option value=\"1\">Enabled</option><option value=\"0\">Paused</option></select></div>\n"
"        <div class=\"field\"><label>Target AI Online (0-1000)</label><input type=\"number\" id=\"ai-target\" min=\"0\" max=\"1000\" value=\"1000\"></div>\n"
"        <div class=\"field\"><label>Join Interval (sec)</label><input type=\"number\" id=\"ai-interval\" min=\"1\" max=\"3600\" value=\"60\"></div>\n"
"        <div class=\"field\"><label>City Logouts</label><select id=\"ai-logout\"><option value=\"1\">Enabled (Realistic)</option><option value=\"0\">Stay Online</option></select></div>\n"
"        <div class=\"field\"><label>Lv.1 Rookgaard Kit</label><select id=\"ai-kit\"><option value=\"1\">Temple Newbie Kit</option><option value=\"0\">Classic Test Kit</option></select></div>\n"
"        <div class=\"field\"><label>Oracle &rarr; Mainland</label><select id=\"ai-oracle\"><option value=\"1\">Enabled (Lv.8 Graduates)</option><option value=\"0\">Rookgaard Only</option></select></div>\n"
"        <div class=\"field\"><label>Sim Speed</label><select id=\"ai-speed\"><option value=\"1\">1x (Real-Time)</option><option value=\"5\">5x Fast</option><option value=\"15\">15x Fast</option><option value=\"30\">30x Turbo</option><option value=\"50\">50x Max Sim</option><option value=\"75\">75x Benchmark</option></select></div>\n"
"      </div>\n"
"      <div class=\"form-row\" style=\"margin-top:12px\">\n"
"        <button type=\"submit\">Apply AI Settings</button>\n"
"        <button type=\"button\" class=\"btn-cyan\" onclick=\"spawnNextAiNow()\">Join Next AI Now</button>\n"
"        <button type=\"button\" class=\"btn-save\" onclick=\"saveWorld()\">Save World Now</button>\n"
"        <button type=\"button\" class=\"btn-sec\" onclick=\"reloadWorldDisk()\">Reload Disk Save</button>\n"
"        <button type=\"button\" class=\"btn-raid\" onclick=\"freshWipeRookgaard()\">Fresh Wipe Rookgaard (Lv.1 Temple)</button>\n"
"      </div>\n"
"      <div class=\"form-row\" style=\"margin-top:8px\">\n"
"        <span style=\"font-size:12px;color:#8b949e;align-self:center;margin-right:4px\">Snapshots:</span>\n"
"        <input type=\"text\" id=\"snap-name\" placeholder=\"Snapshot name (e.g. wave1)\" maxlength=\"40\" style=\"max-width:210px\">\n"
"        <button type=\"button\" class=\"btn-save btn-sm\" onclick=\"saveSnapshotUi()\">Save Snapshot</button>\n"
"        <select id=\"snap-list\" style=\"max-width:210px\"><option value=\"\">-- Saved Snapshots --</option></select>\n"
"        <button type=\"button\" class=\"btn-cyan btn-sm\" onclick=\"restoreSnapshotUi()\">Restore Snapshot</button>\n"
"      </div>\n"
"      <div class=\"form-row\" style=\"margin-top:8px\">\n"
"        <span style=\"font-size:12px;color:#8b949e;align-self:center;margin-right:4px\">World Presets:</span>\n"
"        <button type=\"button\" class=\"btn-cyan btn-sm\" onclick=\"applyAiPreset('distributed','all')\">1000 Distributed World (Instant)</button>\n"
"        <button type=\"button\" class=\"btn-sec btn-sm\" onclick=\"applyAiPreset('oracle','all')\">Oracle Pipeline (Lv.7-8)</button>\n"
"        <button type=\"button\" class=\"btn-sec btn-sm\" onclick=\"applyAiPreset('mixed','all')\">Mixed Rook + Mainland</button>\n"
"        <button type=\"button\" class=\"btn-sec btn-sm\" onclick=\"applyAiPreset('mainland','all')\">Mainland All Cities</button>\n"
"        <button type=\"button\" class=\"btn-sec btn-sm\" onclick=\"applyAiPreset('mainland','thais')\">Thais Focus</button>\n"
"        <button type=\"button\" class=\"btn-sec btn-sm\" onclick=\"applyAiPreset('mainland','carlin')\">Carlin Focus</button>\n"
"        <button type=\"button\" class=\"btn-sec btn-sm\" onclick=\"applyAiPreset('mainland','venore')\">Venore Focus</button>\n"
"      </div>\n"
"      <div class=\"toast toast-success\" id=\"ai-toast\"></div>\n"
"    </form>\n"
"    <div class=\"mini-grid\" id=\"ai-stats-grid\">\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">NPC Queues (Srv/Join/Wait)</div><div class=\"mini-val\" id=\"st-npc-q\">0 / 0 / 0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">Floor Item Pickups</div><div class=\"mini-val\" id=\"st-pickups\">0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">Mob Claims (Claim/Warn/Yield)</div><div class=\"mini-val\" id=\"st-mine\">0 / 0 / 0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">Chat Brain Replies</div><div class=\"mini-val\" id=\"st-chat\">0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">LLM Bridge (Rep/Req)</div><div class=\"mini-val\" id=\"st-llm\">0 / 0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">Trade #5 Ads / Yells</div><div class=\"mini-val\" id=\"st-ads\">0 / 0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">0x7D Safe Trades</div><div class=\"mini-val\" id=\"st-ptrade\">0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">PK Attacks / Kills</div><div class=\"mini-val\" id=\"st-pk-atk\">0 / 0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">Anti-PK Def / Escapes</div><div class=\"mini-val\" id=\"st-pk-def\">0 / 0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">Bounties / Skulled</div><div class=\"mini-val\" id=\"st-bounty\">0 / 0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">Parties / Avg EQ</div><div class=\"mini-val\" id=\"st-party-eq\">0 / 0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">Scenic &amp; Town Roams</div><div class=\"mini-val\" id=\"st-roam\">0</div></div>\n"
"      <div class=\"mini-card\"><div class=\"mini-lbl\">Oracle Graduations</div><div class=\"mini-val\" id=\"st-oracle\">0</div></div>\n"
"    </div>\n"
"    <div class=\"roster-scroll\">\n"
"      <table>\n"
"        <thead>\n"
"          <tr><th>#</th><th>Adventurer</th><th>State</th><th>Lv</th><th>Vocation</th><th>HP</th><th>EQ</th><th>Food</th><th>Gold (+Bank)</th><th>Meta-Goal</th><th>Zone</th><th>Current Action</th><th>Pos</th></tr>\n"
"        </thead>\n"
"        <tbody id=\"ai-roster-table\">\n"
"          <tr><td colspan=\"13\" style=\"text-align:center;color:#8b949e\">Loading persistent AI roster...</td></tr>\n"
"        </tbody>\n"
"      </table>\n"
"    </div>\n"
"  </div>\n"
"  <div class=\"section\">\n"
"    <h2>Create Account &amp; Character</h2>\n"
"    <p style=\"color:#8b949e;font-size:13px;margin-bottom:8px\">Instant registration (no email required). With Rookgaard Kit enabled, new characters start at Lv.1 in Rookgaard Temple alongside the AI players.</p>\n"
"    <form id=\"register-form\" method=\"POST\" action=\"/api/register\">\n"
"      <div class=\"form-row\">\n"
"        <input type=\"number\" id=\"reg-acc\" placeholder=\"Account Number (e.g. 111111)\" min=\"1\" required>\n"
"        <input type=\"text\" id=\"reg-pass\" placeholder=\"Password\" maxlength=\"28\" required>\n"
"        <input type=\"text\" id=\"reg-name\" placeholder=\"Character Name (e.g. Hero)\" maxlength=\"24\" required>\n"
"        <button type=\"submit\">Create Character</button>\n"
"      </div>\n"
"      <div class=\"toast toast-success\" id=\"register-toast\"></div>\n"
"    </form>\n"
"  </div>\n"
"  <div class=\"section\">\n"
"    <h2>Character &amp; Account Admin Editor</h2>\n"
"    <p style=\"color:#8b949e;font-size:13px;margin-bottom:8px\">Modify online or offline character stats, vocation, bank balance, or coordinates.</p>\n"
"    <form id=\"player-form\" method=\"POST\" action=\"/api/player\">\n"
"      <div class=\"form-row\">\n"
"        <input type=\"text\" id=\"pl-name\" placeholder=\"Character Name (e.g. Aldric)\" required>\n"
"        <input type=\"number\" id=\"pl-level\" placeholder=\"Level (1-500)\" min=\"1\" max=\"500\">\n"
"        <select id=\"pl-voc\">\n"
"          <option value=\"-1\">-- Keep Vocation --</option>\n"
"          <option value=\"0\">None (Rook)</option>\n"
"          <option value=\"1\">Knight</option>\n"
"          <option value=\"2\">Paladin</option>\n"
"          <option value=\"3\">Sorcerer</option>\n"
"          <option value=\"4\">Druid</option>\n"
"          <option value=\"5\">Elite Knight</option>\n"
"          <option value=\"6\">Royal Paladin</option>\n"
"          <option value=\"7\">Master Sorcerer</option>\n"
"          <option value=\"8\">Elder Druid</option>\n"
"        </select>\n"
"        <input type=\"number\" id=\"pl-bank\" placeholder=\"Bank Gold\" min=\"0\">\n"
"      </div>\n"
"      <div class=\"form-row\">\n"
"        <input type=\"number\" id=\"pl-x\" placeholder=\"Teleport X\">\n"
"        <input type=\"number\" id=\"pl-y\" placeholder=\"Teleport Y\">\n"
"        <input type=\"number\" id=\"pl-z\" placeholder=\"Teleport Z (0-15)\" min=\"0\" max=\"15\">\n"
"        <button type=\"submit\">Apply Changes</button>\n"
"      </div>\n"
"      <div class=\"toast toast-success\" id=\"player-toast\"></div>\n"
"    </form>\n"
"  </div>\n"
"  <div class=\"section\">\n"
"    <h2>One-Click Raid Triggers</h2>\n"
"    <p style=\"color:#8b949e;font-size:13px;margin-bottom:8px\">Trigger classic mainland boss/city invasions immediately.</p>\n"
"    <div class=\"form-row\">\n"
"      <button type=\"button\" class=\"btn-raid\" onclick=\"triggerRaid('rats')\">Rat Plague (Thais)</button>\n"
"      <button type=\"button\" class=\"btn-raid\" onclick=\"triggerRaid('orcs')\">Orc Invasion (Thais)</button>\n"
"      <button type=\"button\" class=\"btn-raid\" onclick=\"triggerRaid('pirates')\">Pirates (Thais)</button>\n"
"      <button type=\"button\" class=\"btn-raid\" onclick=\"triggerRaid('undead')\">Undead (Darashia)</button>\n"
"    </div>\n"
"    <div class=\"toast toast-success\" id=\"raid-toast\"></div>\n"
"  </div>\n"
"  <div class=\"section\">\n"
"    <h2>Admin Announcement &amp; World Save</h2>\n"
"    <form id=\"broadcast-form\" method=\"POST\" action=\"/api/broadcast\">\n"
"      <div class=\"form-row\">\n"
"        <input type=\"text\" name=\"message\" id=\"broadcast-msg\" placeholder=\"Enter broadcast message...\" required maxlength=\"128\">\n"
"        <button type=\"submit\">Broadcast</button>\n"
"        <button type=\"button\" class=\"btn-save\" onclick=\"saveWorld()\">Save World &amp; Houses</button>\n"
"      </div>\n"
"      <div class=\"toast toast-success\" id=\"broadcast-toast\"></div>\n"
"    </form>\n"
"  </div>\n"
"</div>\n"
"<script>\n"
"var CITIES = [\n"
"  {name:'Rookgaard',x:32097,y:32219},\n"
"  {name:'Carlin',x:32360,y:31782},\n"
"  {name:'Thais',x:32369,y:32241},\n"
"  {name:'Kazordoon',x:32649,y:31925},\n"
"  {name:'Ab\\'Dendriel',x:32732,y:31634},\n"
"  {name:'Venore',x:32957,y:32076},\n"
"  {name:'Edron',x:33217,y:31814},\n"
"  {name:'Darashia',x:33213,y:32454},\n"
"  {name:'Ankrahmun',x:33194,y:32853}\n"
"];\n"
"var ROOK_POIS = [\n"
"  {name:'Temple (Cipfried)',x:32097,y:32219},\n"
"  {name:'Obi Shop',x:32109,y:32204},\n"
"  {name:'Academy / Oracle',x:32097,y:32203},\n"
"  {name:'Al Dee',x:32063,y:32180},\n"
"  {name:'Sheep Pasture',x:32070,y:32212},\n"
"  {name:'Rabbit Fields',x:32106,y:32230},\n"
"  {name:'SE Rat Sewers',x:32102,y:32223},\n"
"  {name:'Lv.2 North Bridge',x:32092,y:32178},\n"
"  {name:'Troll Dungeon',x:32093,y:32145},\n"
"  {name:'Bear Cave',x:32147,y:32194}\n"
"];\n"
"var radarMode = 'auto';\n"
"var lastPlayers = [];\n"
"var aiFormDirty = false;\n"
"function toggleRadarMode() {\n"
"  var cur = getEffectiveRadarMode();\n"
"  radarMode = (cur === 'rook') ? 'world' : 'rook';\n"
"  updateRadarBtn();\n"
"  drawRadar(lastPlayers);\n"
"}\n"
"function getEffectiveRadarMode() {\n"
"  if (radarMode === 'rook' || radarMode === 'world') return radarMode;\n"
"  for (var i = 0; i < lastPlayers.length; i++) {\n"
"    if (lastPlayers[i].x >= 32200 || lastPlayers[i].y < 31950) return 'world';\n"
"  }\n"
"  return window._aiActive ? 'rook' : 'world';\n"
"}\n"
"function updateRadarBtn() {\n"
"  var b = document.getElementById('btn-radar-mode');\n"
"  if (b) b.textContent = (getEffectiveRadarMode() === 'rook') ? 'Switch to Full World Map' : 'Switch to Rookgaard Zoom';\n"
"}\n"
"function esc(s) {\n"
"  return String(s == null ? '' : s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;');\n"
"}\n"
"function goalPillClass(g) {\n"
"  if (!g || g === 'Offline') return 'pill pill-off';\n"
"  if (g.indexOf('PK Hunt') >= 0 || g.indexOf('Heal') >= 0 || g.indexOf('Retreat') >= 0) return 'pill pill-heal';\n"
"  if (g.indexOf('Anti-PK') >= 0) return 'pill pill-human';\n"
"  if (g.indexOf('Skull') >= 0 || g.indexOf('Food') >= 0) return 'pill pill-warn';\n"
"  if (g.indexOf('Shop') >= 0 || g.indexOf('Trade') >= 0) return 'pill pill-shop';\n"
"  if (g.indexOf('Roam') >= 0) return 'pill pill-rook';\n"
"  if (g.indexOf('Logout') >= 0 || g.indexOf('Oracle') >= 0) return 'pill pill-city';\n"
"  return 'pill pill-ai';\n"
"}\n"
"function drawRadar(players) {\n"
"  lastPlayers = players || [];\n"
"  var c = document.getElementById('world-radar');\n"
"  if (!c || !c.getContext) return;\n"
"  var ctx = c.getContext('2d');\n"
"  var isRook = (getEffectiveRadarMode() === 'rook');\n"
"  ctx.clearRect(0, 0, c.width, c.height);\n"
"  ctx.strokeStyle = '#1e293b'; ctx.lineWidth = 1;\n"
"  for (var gx=0; gx<c.width; gx+=65) { ctx.beginPath(); ctx.moveTo(gx,0); ctx.lineTo(gx,c.height); ctx.stroke(); }\n"
"  for (var gy=0; gy<c.height; gy+=65) { ctx.beginPath(); ctx.moveTo(0,gy); ctx.lineTo(c.width,gy); ctx.stroke(); }\n"
"  function mapX(x) { return isRook ? ((x - 31985) / 210) * c.width : ((x - 31900) / 1600) * c.width; }\n"
"  function mapY(y) { return isRook ? ((y - 32075) / 190) * c.height : ((y - 31500) / 1500) * c.height; }\n"
"  ctx.font = '11px monospace';\n"
"  var pts = isRook ? ROOK_POIS : CITIES;\n"
"  for (var i=0; i<pts.length; i++) {\n"
"    var ct = pts[i], cx = mapX(ct.x), cy = mapY(ct.y);\n"
"    ctx.fillStyle = '#475569'; ctx.fillRect(cx-3, cy-3, 6, 6);\n"
"    ctx.fillStyle = '#64748b'; ctx.fillText(ct.name, cx+6, cy+3);\n"
"  }\n"
"  for (var j=0; j<lastPlayers.length; j++) {\n"
"    var p = lastPlayers[j], px = mapX(p.x), py = mapY(p.y);\n"
"    var sk = p.skull && p.skull >= 3;\n"
"    ctx.beginPath(); ctx.arc(px, py, p.is_bot ? (sk ? 5.5 : 4.5) : 6, 0, Math.PI*2);\n"
"    ctx.fillStyle = sk ? '#ef4444' : (p.is_bot ? '#38bdf8' : '#4ade80'); ctx.fill();\n"
"    ctx.fillStyle = sk ? '#fecaca' : (p.is_bot ? '#bae6fd' : '#f0c040');\n"
"    var lbl = p.name + ' (L' + p.level + (p.z !== 7 ? ',z' + p.z : '') + ')';\n"
"    ctx.fillText(lbl, px+7, py+4);\n"
"  }\n"
"}\n"
"function fmtUptime(s) {\n"
"  var d=Math.floor(s/86400), h=Math.floor((s%86400)/3600), m=Math.floor((s%3600)/60), sec=s%60;\n"
"  var res=\"\"; if (d>0) res+=d+\"d \"; if (h>0||d>0) res+=h+\"h \"; if (m>0||h>0||d>0) res+=m+\"m \"; res+=sec+\"s\";\n"
"  return res;\n"
"}\n"
"function showToast(id, msg) {\n"
"  var t = document.getElementById(id);\n"
"  if (!t) return;\n"
"  t.textContent = msg;\n"
"  t.style.display = 'block';\n"
"  setTimeout(function(){ t.style.display = 'none'; }, 4500);\n"
"}\n"
"function updateAiRoster() {\n"
"  fetch('/api/ai').then(function(r){return r.json();}).then(function(d){\n"
"    window._aiActive = !!d.enabled;\n"
"    updateRadarBtn();\n"
"    var st = document.getElementById('ai-pill-state');\n"
"    st.textContent = d.enabled ? 'DIRECTOR ACTIVE' : 'DIRECTOR PAUSED';\n"
"    st.className = d.enabled ? 'pill pill-human' : 'pill pill-off';\n"
"    document.getElementById('ai-pill-pop').textContent = 'AI Online: ' + (d.online_count || 0) + ' / ' + (d.target_online || 0);\n"
"    document.getElementById('ai-pill-next').textContent = (d.enabled && d.online_count < d.target_online) ? ('Next Temple Join: ' + (d.next_join_sec || 0) + 's') : 'Next Temple Join: --';\n"
"    document.getElementById('ai-pill-speed').textContent = 'Sim Speed: ' + (d.sim_speed || 1) + 'x';\n"
"    var s = d.stats || {};\n"
"    var llmPill = document.getElementById('ai-pill-llm');\n"
"    if (llmPill) {\n"
"      var lReq = s.llm_stub_requests || 0, lRep = s.llm_stub_replies || 0;\n"
"      llmPill.textContent = 'LLM Bridge: ' + lRep + ' / ' + lReq;\n"
"      llmPill.className = lRep > 0 ? 'pill pill-human' : (lReq > 0 ? 'pill pill-shop' : 'pill pill-off');\n"
"    }\n"
"    function setTxt(id, v) { var el = document.getElementById(id); if (el) el.textContent = v; }\n"
"    setTxt('st-npc-q', (s.npc_queue_served || 0) + ' / ' + (s.npc_queue_joins || 0) + ' / ' + (s.npc_queue_waits || 0));\n"
"    setTxt('st-pickups', String(s.floor_pickups || 0));\n"
"    setTxt('st-mine', (s.mine_claims || 0) + ' / ' + (s.mine_warnings || 0) + ' / ' + (s.mine_yields || 0));\n"
"    setTxt('st-chat', String(s.chat_replies || 0));\n"
"    setTxt('st-llm', (s.llm_stub_replies || 0) + ' / ' + (s.llm_stub_requests || 0));\n"
"    setTxt('st-ads', (s.trade_channel_ads || 0) + ' / ' + (s.trade_yells || 0));\n"
"    setTxt('st-ptrade', String(s.player_trades || 0));\n"
"    setTxt('st-pk-atk', (s.pk_attacks || 0) + ' / ' + (s.pk_kills || 0));\n"
"    setTxt('st-pk-def', (s.pk_defenses || 0) + ' / ' + (s.pk_escapes || 0));\n"
"    setTxt('st-roam', String(s.roam_trips || 0));\n"
"    setTxt('st-oracle', String(s.oracle_graduations || 0));\n"
"    if (!aiFormDirty) {\n"
"      document.getElementById('ai-enabled').value = d.enabled ? '1' : '0';\n"
"      document.getElementById('ai-target').value = d.target_online;\n"
"      document.getElementById('ai-interval').value = d.join_interval_sec;\n"
"      document.getElementById('ai-logout').value = d.city_logout_enabled ? '1' : '0';\n"
"      document.getElementById('ai-kit').value = d.rook_newbie_kit ? '1' : '0';\n"
"      var orEl = document.getElementById('ai-oracle');\n"
"      if (orEl && d.allow_oracle_mainland !== undefined) orEl.value = d.allow_oracle_mainland ? '1' : '0';\n"
"      var spEl = document.getElementById('ai-speed');\n"
"      if (spEl && d.sim_speed) spEl.value = String(d.sim_speed);\n"
"    }\n"
"    var tb = document.getElementById('ai-roster-table');\n"
"    if (!d.roster || d.roster.length === 0) {\n"
"      setTxt('st-bounty', (s.bounty_kills || 0) + ' / 0');\n"
"      setTxt('st-party-eq', '0 / 0');\n"
"      tb.innerHTML = '<tr><td colspan=\"13\" style=\"text-align:center;color:#8b949e\">AI roster not initialized yet (enable AI Director or run Fresh Wipe)</td></tr>';\n"
"      return;\n"
"    }\n"
"    var h = '', nRook = 0, nMain = 0, nStay = 0, nSkulled = 0, nParty = 0, eqSum = 0, eqCnt = 0;\n"
"    for (var i=0; i<d.roster.length; i++) {\n"
"      var r = d.roster[i];\n"
"      if (r.is_rookstayer) nStay++;\n"
"      if (r.online) {\n"
"        if (r.x >= 32200 || r.y < 31950) nMain++; else nRook++;\n"
"        if (r.skull >= 3) nSkulled++;\n"
"        if (r.in_party) nParty++;\n"
"        eqSum += (r.eq_score || 0); eqCnt++;\n"
"      }\n"
"      var hpPct = Math.round(r.health * 100 / Math.max(1, r.max_health));\n"
"      var vocHtml = '<span class=\"voc-badge\">' + esc(r.vocation || 'None') + '</span>';\n"
"      if (r.is_rookstayer) vocHtml += ' <span class=\"pill pill-rook\">ROOKSTAYER</span>';\n"
"      if (r.in_party) vocHtml += ' <span class=\"pill pill-city\">PARTY</span>';\n"
"      if (r.skull === 4) vocHtml += ' <span class=\"pill pill-heal\">RED SKULL</span>';\n"
"      else if (r.skull === 3) vocHtml += ' <span class=\"pill pill-warn\">SKULL</span>';\n"
"      var eqHtml = (r.eq_score || 0) + ' <small style=\"color:#8b949e\">(A' + (r.armor || 0) + ')</small>';\n"
"      var goldHtml = r.gold + ' gp' + (r.bank_balance > 0 ? ' <small style=\"color:#8b949e\">(+' + r.bank_balance + ')</small>' : '');\n"
"      var goalHtml = '<span class=\"' + goalPillClass(r.goal) + '\">' + esc(r.goal) + '</span>';\n"
"      if (r.queue_pos > 0) goalHtml += ' <span class=\"pill pill-shop\">Q#' + r.queue_pos + '</span>';\n"
"      h += '<tr style=\"' + (r.online ? '' : 'opacity:0.62') + '\">';\n"
"      var natBadge = r.nationality ? ' <small style=\"color:#8b949e\">[' + esc(String(r.nationality).toUpperCase()) + ']</small>' : '';\n"
"      h += '<td>' + (r.roster_index + 1) + '</td>';\n"
"      h += '<td><strong>' + esc(r.name) + '</strong>' + natBadge + '</td>';\n"
"      h += '<td><span class=\"' + (r.online ? 'pill pill-human' : 'pill pill-off') + '\">' + (r.online ? 'ONLINE' : 'OFFLINE') + '</span></td>';\n"
"      h += '<td>' + r.level + '</td>';\n"
"      h += '<td>' + vocHtml + '</td>';\n"
"      h += '<td><div class=\"bar-wrap\"><div class=\"bar-hp\" style=\"width:'+hpPct+'%\"></div></div>' + r.health + '/' + r.max_health + '</td>';\n"
"      h += '<td>' + eqHtml + '</td>';\n"
"      h += '<td>' + r.food_items + ' items (' + r.food_seconds + 's)</td>';\n"
"      h += '<td>' + goldHtml + '</td>';\n"
"      h += '<td>' + goalHtml + '</td>';\n"
"      h += '<td>' + esc(r.zone) + '</td>';\n"
"      h += '<td>' + esc(r.status_text) + '</td>';\n"
"      h += '<td>(' + r.x + ',' + r.y + ',' + r.z + ')</td>';\n"
"      h += '</tr>';\n"
"    }\n"
"    setTxt('st-bounty', (s.bounty_kills || 0) + ' / ' + nSkulled);\n"
"    setTxt('st-party-eq', nParty + ' / ' + (eqCnt > 0 ? Math.round(eqSum / eqCnt) : 0));\n"
"    setTxt('ai-pill-world', 'Rook: ' + nRook + ' | Mainland: ' + nMain + ' | Rookstayers: ' + nStay);\n"
"    tb.innerHTML = h;\n"
"  }).catch(function(e){ console.error(e); });\n"
"}\n"
"function updateStatus() {\n"
"  fetch('/api/status').then(function(r){return r.json();}).then(function(d){\n"
"    document.getElementById('val-platform').textContent = d.platform || 'TibiaESP';\n"
"    document.getElementById('val-uptime').textContent = fmtUptime(d.uptime_seconds || 0);\n"
"    document.getElementById('val-players').textContent = (d.player_count || 0) + ' / ' + (d.max_players || 8);\n"
"    document.getElementById('val-ai').textContent = (d.ai_online || 0) + ' / ' + (d.ai_target || 0);\n"
"    document.getElementById('val-monsters').textContent = (d.monsters_active || 0) + ' / ' + (d.monsters_total || 200);\n"
"    document.getElementById('val-spawns').textContent = (d.monster_homes_total || 0);\n"
"    document.getElementById('val-houses').textContent = (d.houses_owned || 0) + ' / ' + (d.houses_total || 0);\n"
"    if (d.free_heap > 0) {\n"
"      document.getElementById('val-memory').textContent = Math.round(d.free_heap/1024) + ' KB Free';\n"
"    } else {\n"
"      document.getElementById('val-memory').textContent = 'Static / Bounded';\n"
"    }\n"
"    window._aiActive = !!d.ai_enabled;\n"
"    updateRadarBtn();\n"
"    drawRadar(d.players || []);\n"
"    var tb = document.getElementById('player-table');\n"
"    if (!d.players || d.players.length === 0) {\n"
"      tb.innerHTML = '<tr><td colspan=\"8\" style=\"text-align:center;color:#8b949e\">No players online</td></tr>';\n"
"    } else {\n"
"      var h = '';\n"
"      for (var i=0; i<d.players.length; i++) {\n"
"        var p = d.players[i];\n"
"        var hpPct = Math.round(p.health * 100 / Math.max(1, p.max_health));\n"
"        var manaPct = Math.round(p.mana * 100 / Math.max(1, p.max_mana));\n"
"        var roleHtml = p.is_bot ? ('<span class=\"' + goalPillClass(p.goal) + '\">AI &bull; ' + esc(p.goal || 'Active') + '</span>') : '<span class=\"pill pill-human\">HUMAN</span>';\n"
"        var pNat = p.nationality ? ' <small style=\"color:#8b949e\">[' + esc(String(p.nationality).toUpperCase()) + ']</small>' : '';\n"
"        h += '<tr>';\n"
"        h += '<td><strong>' + esc(p.name) + '</strong>' + pNat + '</td>';\n"
"        h += '<td>' + roleHtml + '</td>';\n"
"        h += '<td>' + p.level + '</td>';\n"
"        h += '<td><span class=\"voc-badge\">' + esc(p.vocation) + '</span></td>';\n"
"        h += '<td><div class=\"bar-wrap\"><div class=\"bar-hp\" style=\"width:'+hpPct+'%\"></div></div> ' + p.health + '/' + p.max_health + '</td>';\n"
"        h += '<td><div class=\"bar-wrap\"><div class=\"bar-mana\" style=\"width:'+manaPct+'%\"></div></div> ' + p.mana + '/' + p.max_mana + '</td>';\n"
"        h += '<td>' + (p.bank_balance || 0) + ' gp</td>';\n"
"        h += '<td>(' + p.x + ', ' + p.y + ', ' + p.z + ')</td>';\n"
"        h += '</tr>';\n"
"      }\n"
"      tb.innerHTML = h;\n"
"    }\n"
"  }).catch(function(e){ console.error(e); });\n"
"  updateAiRoster();\n"
"}\n"
"['ai-enabled','ai-target','ai-interval','ai-logout','ai-kit','ai-oracle','ai-speed'].forEach(function(id){\n"
"  var el = document.getElementById(id);\n"
"  if (el) el.addEventListener('change', function(){ aiFormDirty = true; });\n"
"});\n"
"document.getElementById('ai-config-form').addEventListener('submit', function(e){\n"
"  e.preventDefault();\n"
"  var payload = {\n"
"    enabled: parseInt(document.getElementById('ai-enabled').value, 10),\n"
"    target_online: parseInt(document.getElementById('ai-target').value || '0', 10),\n"
"    join_interval_sec: parseInt(document.getElementById('ai-interval').value || '60', 10),\n"
"    city_logout_enabled: parseInt(document.getElementById('ai-logout').value, 10),\n"
"    rook_newbie_kit: parseInt(document.getElementById('ai-kit').value, 10),\n"
"    allow_oracle_mainland: parseInt(document.getElementById('ai-oracle').value, 10),\n"
"    sim_speed: parseInt(document.getElementById('ai-speed').value || '1', 10)\n"
"  };\n"
"  fetch('/api/ai/config', {\n"
"    method: 'POST',\n"
"    headers: { 'Content-Type': 'application/json', 'Accept': 'application/json' },\n"
"    body: JSON.stringify(payload)\n"
"  }).then(function(r){ return r.json(); }).then(function(d){\n"
"    aiFormDirty = false;\n"
"    showToast('ai-toast', 'AI Director updated: target ' + d.target_online + ' AI, join interval ' + d.join_interval_sec + 's, Oracle->Mainland ' + (d.allow_oracle_mainland ? 'ON' : 'OFF') + ', speed ' + (d.sim_speed || 1) + 'x.');\n"
"    updateStatus();\n"
"  });\n"
"});\n"
"function applyAiPreset(mode, city) {\n"
"  fetch('/api/ai/preset', {\n"
"    method: 'POST',\n"
"    headers: { 'Content-Type': 'application/json', 'Accept': 'application/json' },\n"
"    body: JSON.stringify({ mode: mode, city: city || 'all' })\n"
"  }).then(function(r){ return r.json(); }).then(function(d){\n"
"    aiFormDirty = false;\n"
"    showToast('ai-toast', d.status === 'ok' ? ('Applied AI world preset: ' + d.mode + ' (' + d.city + ') across ' + d.configured + ' persistent adventurers!') : 'Failed to apply AI preset.');\n"
"    updateStatus();\n"
"  });\n"
"}\n"
"function spawnNextAiNow() {\n"
"  fetch('/api/ai/spawn_now', { method: 'POST', headers: { 'Accept': 'application/json' } }).then(function(r){ return r.json(); }).then(function(d){\n"
"    showToast('ai-toast', d.spawned ? ('AI adventurer joined in Rookgaard Temple (' + d.online_count + ' online)!') : 'No eligible offline AI ready to join (check target or session cap).');\n"
"    updateStatus();\n"
"  });\n"
"}\n"
"function freshWipeRookgaard() {\n"
"  if (!confirm('FRESH WIPE WARNING: This will disconnect everyone, wipe all saved characters & house owners, and start a fresh Level 1 Rookgaard Temple world with 150 AI players joining at 1-minute intervals. Continue?')) return;\n"
"  fetch('/api/ai/wipe', { method: 'POST', headers: { 'Accept': 'application/json' } }).then(function(r){ return r.json(); }).then(function(d){\n"
"    aiFormDirty = false;\n"
"    showToast('ai-toast', 'Fresh Rookgaard wipe complete! Register or log in to start at Level 1 in Rookgaard Temple.');\n"
"    updateStatus();\n"
"  });\n"
"}\n"
"function triggerRaid(name) {\n"
"  fetch('/api/raid', {\n"
"    method: 'POST',\n"
"    headers: { 'Content-Type': 'application/json', 'Accept': 'application/json' },\n"
"    body: JSON.stringify({ raid: name })\n"
"  }).then(function(r){ return r.json(); }).then(function(d){\n"
"    showToast('raid-toast', d.triggered ? ('Triggered raid: ' + name) : ('Failed to trigger raid: ' + name));\n"
"    updateStatus();\n"
"  });\n"
"}\n"
"function saveWorld() {\n"
"  fetch('/api/save', { method: 'POST', headers: { 'Accept': 'application/json' } }).then(function(r){ return r.json(); }).then(function(d){\n"
"    var msg = 'Complete Server Save finished (' + (d.saved_players || 0) + ' characters, houses & map persisted)!';\n"
"    showToast('broadcast-toast', msg);\n"
"    showToast('ai-toast', msg);\n"
"  });\n"
"}\n"
"function refreshSnapshotsUi() {\n"
"  fetch('/api/snapshots').then(function(r){ return r.json(); }).then(function(d){\n"
"    var sel = document.getElementById('snap-list');\n"
"    if (!sel || !d.snapshots) return;\n"
"    var prev = sel.value;\n"
"    sel.innerHTML = '<option value=\"\">-- Saved Snapshots (' + d.snapshots.length + ') --</option>';\n"
"    for (var i = 0; i < d.snapshots.length; ++i) {\n"
"      var opt = document.createElement('option');\n"
"      opt.value = d.snapshots[i]; opt.textContent = d.snapshots[i];\n"
"      sel.appendChild(opt);\n"
"    }\n"
"    if (prev) sel.value = prev;\n"
"  }).catch(function(){});\n"
"}\n"
"function saveSnapshotUi() {\n"
"  var nm = (document.getElementById('snap-name').value || '').trim() || ('snap_' + Math.floor(Date.now()/1000));\n"
"  fetch('/api/snapshot/save', { method: 'POST', headers: { 'Content-Type': 'application/json', 'Accept': 'application/json' }, body: JSON.stringify({ name: nm }) })\n"
"    .then(function(r){ return r.json(); }).then(function(d){\n"
"      showToast('ai-toast', d.saved ? ('Saved snapshot \"' + d.snapshot + '\"!') : 'Failed to save snapshot (use A-Z, 0-9, _, -).');\n"
"      refreshSnapshotsUi();\n"
"    });\n"
"}\n"
"function restoreSnapshotUi() {\n"
"  var nm = document.getElementById('snap-list').value || (document.getElementById('snap-name').value || '').trim();\n"
"  if (!nm) { showToast('ai-toast', 'Select or type a snapshot name to restore.'); return; }\n"
"  fetch('/api/snapshot/restore', { method: 'POST', headers: { 'Content-Type': 'application/json', 'Accept': 'application/json' }, body: JSON.stringify({ name: nm }) })\n"
"    .then(function(r){ return r.json(); }).then(function(d){\n"
"      aiFormDirty = false;\n"
"      showToast('ai-toast', d.restored ? ('Restored snapshot \"' + d.snapshot + '\" (' + d.online_ai + ' AI online)!') : ('Snapshot not found: ' + nm));\n"
"      updateStatus();\n"
"    });\n"
"}\n"
"function reloadWorldDisk() {\n"
"  fetch('/api/load', { method: 'POST', headers: { 'Content-Type': 'application/json', 'Accept': 'application/json' }, body: '{}' })\n"
"    .then(function(r){ return r.json(); }).then(function(d){\n"
"      aiFormDirty = false;\n"
"      showToast('ai-toast', d.loaded ? ('Reloaded disk state (' + d.online_ai + ' AI online)!') : 'Reload failed.');\n"
"      updateStatus();\n"
"    });\n"
"}\n"
"document.getElementById('register-form').addEventListener('submit', function(e){\n"
"  e.preventDefault();\n"
"  var payload = {\n"
"    account: parseInt(document.getElementById('reg-acc').value || '0', 10),\n"
"    password: document.getElementById('reg-pass').value,\n"
"    name: document.getElementById('reg-name').value.trim()\n"
"  };\n"
"  fetch('/api/register', {\n"
"    method: 'POST',\n"
"    headers: { 'Content-Type': 'application/json', 'Accept': 'application/json' },\n"
"    body: JSON.stringify(payload)\n"
"  }).then(function(r){ return r.json(); }).then(function(d){\n"
"    showToast('register-toast', d.created ? ('Created character ' + d.character + ' on account ' + d.account + '!') : ('Error: ' + (d.error || 'Registration failed')));\n"
"    updateStatus();\n"
"  });\n"
"});\n"
"document.getElementById('player-form').addEventListener('submit', function(e){\n"
"  e.preventDefault();\n"
"  var payload = {\n"
"    name: document.getElementById('pl-name').value.trim(),\n"
"    level: parseInt(document.getElementById('pl-level').value || '0', 10),\n"
"    vocation: parseInt(document.getElementById('pl-voc').value || '-1', 10),\n"
"    bank_balance: parseInt(document.getElementById('pl-bank').value || '-1', 10),\n"
"    x: parseInt(document.getElementById('pl-x').value || '0', 10),\n"
"    y: parseInt(document.getElementById('pl-y').value || '0', 10),\n"
"    z: parseInt(document.getElementById('pl-z').value || '-1', 10)\n"
"  };\n"
"  fetch('/api/player', {\n"
"    method: 'POST',\n"
"    headers: { 'Content-Type': 'application/json', 'Accept': 'application/json' },\n"
"    body: JSON.stringify(payload)\n"
"  }).then(function(r){ return r.json(); }).then(function(d){\n"
"    showToast('player-toast', d.updated ? ('Updated character ' + payload.name) : ('Character not found: ' + payload.name));\n"
"    updateStatus();\n"
"  });\n"
"});\n"
"document.getElementById('broadcast-form').addEventListener('submit', function(e){\n"
"  e.preventDefault();\n"
"  var input = document.getElementById('broadcast-msg');\n"
"  var msg = input.value.trim();\n"
"  if (!msg) return;\n"
"  fetch('/api/broadcast', {\n"
"    method: 'POST',\n"
"    headers: { 'Content-Type': 'application/json', 'Accept': 'application/json' },\n"
"    body: JSON.stringify({ message: msg })\n"
"  }).then(function(r){ return r.json(); }).then(function(d){\n"
"    showToast('broadcast-toast', 'Broadcast sent: \"' + msg + '\"');\n"
"    input.value = '';\n"
"  });\n"
"});\n"
"updateStatus();\n"
"refreshSnapshotsUi();\n"
"setInterval(updateStatus, 2500);\n"
"</script>\n"
"</body>\n"
"</html>\n";

struct StrBuf {
    char* buf;
    size_t cap;
    size_t len;
};

static void strbuf_init(StrBuf* sb, char* buf, size_t cap)
{
    sb->buf = buf;
    sb->cap = cap;
    sb->len = 0;
    if (cap > 0) {
        sb->buf[0] = '\0';
    }
}

static inline void strbuf_raw(StrBuf* sb, const char* str, size_t slen)
{
    if (sb->len + slen < sb->cap) {
        memcpy(sb->buf + sb->len, str, slen);
        sb->len += slen;
    }
}

#define STRBUF_LIT(sb, lit) strbuf_raw((sb), (lit), sizeof(lit) - 1u)

static inline void strbuf_u32(StrBuf* sb, uint32_t v)
{
    if (sb->len + 12u >= sb->cap) return;
    char* p = sb->buf + sb->len;
    if (v < 10u) {
        p[0] = (char)('0' + v);
        sb->len += 1u;
        return;
    }
    static const char kDigits200[201] =
        "0001020304050607080910111213141516171819"
        "2021222324252627282930313233343536373839"
        "4041424344454647484950515253545556575859"
        "6061626364656667686970717273747576777879"
        "8081828384858687888990919293949596979899";
    if (v < 100u) {
        p[0] = kDigits200[v * 2u];
        p[1] = kDigits200[v * 2u + 1u];
        sb->len += 2u;
        return;
    }
    if (v < 10000u) {
        if (v < 1000u) {
            uint32_t q = v / 100u;
            uint32_t r = (v - q * 100u) * 2u;
            p[0] = (char)('0' + q);
            p[1] = kDigits200[r];
            p[2] = kDigits200[r + 1u];
            sb->len += 3u;
        } else {
            uint32_t q = (v / 100u) * 2u;
            uint32_t r = (v % 100u) * 2u;
            p[0] = kDigits200[q];
            p[1] = kDigits200[q + 1u];
            p[2] = kDigits200[r];
            p[3] = kDigits200[r + 1u];
            sb->len += 4u;
        }
        return;
    }
    char tmp[12];
    int n = 0;
    while (v >= 100u) {
        uint32_t r = (v % 100u) * 2u;
        v /= 100u;
        tmp[n++] = kDigits200[r + 1u];
        tmp[n++] = kDigits200[r];
    }
    if (v < 10u) {
        tmp[n++] = (char)('0' + v);
    } else {
        uint32_t r = v * 2u;
        tmp[n++] = kDigits200[r + 1u];
        tmp[n++] = kDigits200[r];
    }
    for (int i = 0; i < n; ++i) {
        p[i] = tmp[n - 1 - i];
    }
    sb->len += (size_t)n;
}

static inline void strbuf_json_str(StrBuf* sb, const char* src)
{
    if (!src) return;
    char* dst = sb->buf;
    size_t di = sb->len;
    size_t cap = sb->cap;
    const unsigned char* s = (const unsigned char*)src;
    while (*s && di + 2u < cap) {
        unsigned char c = *s++;
        if (c >= 0x20u && c != '"' && c != '\\') {
            dst[di++] = (char)c;
        } else if (c == '"' || c == '\\') {
            dst[di++] = '\\';
            dst[di++] = (char)c;
        } else {
            dst[di++] = ' ';
        }
    }
    sb->len = di;
}

static inline void strbuf_finish(StrBuf* sb)
{
    if (sb && sb->buf && sb->cap > 0) {
        sb->buf[sb->len < sb->cap ? sb->len : (sb->cap - 1u)] = '\0';
    }
}

static void strbuf_append(StrBuf* sb, const char* str)
{
    if (!sb || !str) return;
    strbuf_raw(sb, str, strlen(str));
}

static void strbuf_printf(StrBuf* sb, const char* fmt, ...)
{
    if (!sb) return;
    if (sb->len >= sb->cap - 1) return;
    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(sb->buf + sb->len, sb->cap - sb->len, fmt, args);
    va_end(args);
    if (written > 0) {
        sb->len += (size_t)written;
        if (sb->len >= sb->cap) {
            sb->len = sb->cap - 1;
            sb->buf[sb->len] = '\0';
        }
    }
}

static const char* get_vocation_name(uint8_t voc)
{
    switch (voc) {
        case 1: return "Knight";
        case 2: return "Paladin";
        case 3: return "Sorcerer";
        case 4: return "Druid";
        case 5: return "Elite Knight";
        case 6: return "Royal Paladin";
        case 7: return "Master Sorcerer";
        case 8: return "Elder Druid";
        default: return "None";
    }
}

static void url_decode(char* dst, size_t dst_cap, const char* src, size_t src_len)
{
    size_t di = 0;
    for (size_t si = 0; si < src_len && di + 1 < dst_cap; ++si) {
        if (src[si] == '+') {
            dst[di++] = ' ';
        } else if (src[si] == '%' && si + 2 < src_len) {
            char hex[3];
            hex[0] = src[si + 1];
            hex[1] = src[si + 2];
            hex[2] = '\0';
            char* endp = 0;
            long val = strtol(hex, &endp, 16);
            if (endp && *endp == '\0') {
                dst[di++] = (char)val;
                si += 2;
            } else {
                dst[di++] = src[si];
            }
        } else {
            dst[di++] = src[si];
        }
    }
    dst[di] = '\0';
}

static int extract_json_string(const char* body, const char* key, char* out_buf, size_t out_cap)
{
    if (!body || !key || !out_buf || out_cap == 0) return 0;
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char* p = strstr(body, pattern);
    if (!p) return 0;
    p += strlen(pattern);
    while (*p == ' ' || *p == '\t' || *p == ':') p++;
    if (*p != '\"') return 0;
    p++;
    size_t i = 0;
    while (*p && *p != '\"' && i + 1 < out_cap) {
        if (*p == '\\' && *(p + 1)) {
            p++;
        }
        out_buf[i++] = *p++;
    }
    out_buf[i] = '\0';
    return 1;
}

static void json_escape_into(char* dst, size_t dst_cap, const char* src)
{
    if (!dst || dst_cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t di = 0;
    for (size_t si = 0; src[si] != '\0' && di + 1 < dst_cap; ++si) {
        unsigned char c = (unsigned char)src[si];
        if (c == '"' || c == '\\') {
            if (di + 2 >= dst_cap) break;
            dst[di++] = '\\';
            dst[di++] = (char)c;
        } else if (c < 0x20u) {
            dst[di++] = ' ';
        } else {
            dst[di++] = (char)c;
        }
    }
    dst[di] = '\0';
}

static int extract_json_int64(const char* body, const char* key, int64_t* out_val)
{
    if (!body || !key || !out_val) return 0;
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char* p = strstr(body, pattern);
    if (!p) return 0;
    p += strlen(pattern);
    while (*p == ' ' || *p == '\t' || *p == ':') p++;
    if (*p == '\"') p++;
    if (strncmp(p, "true", 4) == 0) {
        *out_val = 1;
        return 1;
    }
    if (strncmp(p, "false", 5) == 0) {
        *out_val = 0;
        return 1;
    }
    if ((*p >= '0' && *p <= '9') || *p == '-') {
        *out_val = (int64_t)strtoll(p, 0, 10);
        return 1;
    }
    return 0;
}

static int extract_form_string(const char* body, const char* key, char* out_buf, size_t out_cap)
{
    if (!body || !key || !out_buf || out_cap == 0) return 0;
    size_t klen = strlen(key);
    const char* p = body;
    while (p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            p += klen + 1;
            const char* end = strchr(p, '&');
            size_t len = end ? (size_t)(end - p) : strlen(p);
            url_decode(out_buf, out_cap, p, len);
            return 1;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    return 0;
}

static void http_client_close(HttpClient* client)
{
    if (!client->active) return;
    net_close(client->sock);
    client->sock = NET_INVALID_SOCK;
    client->active = 0;
    client->used = 0;
}

int http_server_init(HttpServer* srv, GameWorld* world, GameSession* sessions, int max_sessions, uint16_t port)
{
    memset(srv, 0, sizeof(*srv));
    srv->world = world;
    srv->sessions = sessions;
    srv->max_sessions = max_sessions;
    srv->start_time_ms = net_now_ms();
    srv->port = port;

    for (int i = 0; i < HTTP_SERVER_MAX_CLIENTS; ++i) {
        srv->clients[i].sock = NET_INVALID_SOCK;
        srv->clients[i].active = 0;
    }

    srv->listener = net_listen(port);
    if (srv->listener == NET_INVALID_SOCK && port == 80) {
        /* Fall back to port 8080 if 80 is occupied */
        port = 8080;
        srv->port = port;
        srv->listener = net_listen(port);
    }

    if (srv->listener == NET_INVALID_SOCK) {
        printf("[HTTP] Failed to bind HTTP server listener on port %u\n", (unsigned)port);
        return 0;
    }

    printf("[HTTP] Web dashboard listening on http://0.0.0.0:%u/\n", (unsigned)srv->port);
    return 1;
}

void http_server_shutdown(HttpServer* srv)
{
    for (int i = 0; i < HTTP_SERVER_MAX_CLIENTS; ++i) {
        if (srv->clients[i].active) {
            http_client_close(&srv->clients[i]);
        }
    }
    if (srv->listener != NET_INVALID_SOCK) {
        net_close(srv->listener);
        srv->listener = NET_INVALID_SOCK;
    }
}

net_sock http_server_listener(const HttpServer* srv)
{
    return srv ? srv->listener : NET_INVALID_SOCK;
}

void http_server_accept(HttpServer* srv)
{
    char peer_ip[32];
    net_sock client_sock = net_accept(srv->listener, peer_ip, (int)sizeof(peer_ip));
    if (client_sock == NET_INVALID_SOCK) {
        return;
    }

    HttpClient* free_client = 0;
    for (int i = 0; i < HTTP_SERVER_MAX_CLIENTS; ++i) {
        if (!srv->clients[i].active) {
            free_client = &srv->clients[i];
            break;
        }
    }

    if (!free_client) {
        net_close(client_sock);
        return;
    }

    free_client->sock = client_sock;
    free_client->active = 1;
    free_client->used = 0;
    free_client->deadline_ms = net_now_ms() + 3000u * net_get_time_scale();
    snprintf(free_client->peer_ip, sizeof(free_client->peer_ip), "%s", peer_ip);
    free_client->buffer[0] = '\0';
}

static void handle_get_root(HttpClient* client)
{
    char header[256];
    size_t html_len = sizeof(s_dashboard_html) - 1;
    int hlen = snprintf(header, sizeof(header),
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Type: text/html; charset=utf-8\r\n"
                        "Content-Length: %u\r\n"
                        "Connection: close\r\n\r\n",
                        (unsigned)html_len);
    if (hlen > 0) {
        net_send_all(client->sock, (const uint8_t*)header, hlen, CLIENT_SEND_TIMEOUT_MS);
    }
    net_send_all(client->sock, (const uint8_t*)s_dashboard_html, (int)html_len, CLIENT_SEND_TIMEOUT_MS);
}

/* GET /api/perf: the section profiler as plain text; ?reset=1 restarts it. */
static void handle_get_perf(HttpClient* client, int reset)
{
    static char report[8192];
    int n = perf_report(report, (int)sizeof(report));
    if (n < 0) n = 0;
    if (n >= (int)sizeof(report)) n = (int)sizeof(report) - 1;
    if (reset) {
        perf_reset();
    }
    char header[160];
    int hn = snprintf(header, sizeof(header),
                      "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\n"
                      "Content-Length: %d\r\nConnection: close\r\n\r\n", n);
    net_send_all(client->sock, (const uint8_t*)header, hn, CLIENT_SEND_TIMEOUT_MS);
    net_send_all(client->sock, (const uint8_t*)report, n, CLIENT_SEND_TIMEOUT_MS);
}

static void handle_get_status(HttpServer* srv, HttpClient* client)
{
#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
    static char json_body[4096];
#else
    static char json_body[524288];
#endif

    uint32_t t0_perf = perf_now_us();
    uint32_t now = net_now_ms();
    uint32_t uptime_sec = (now - srv->start_time_ms) / 1000u;

    int online_count = 0;
    static uint16_t s_online_slots[MAX_GAME_SESSIONS];
    if (srv->world) {
        for (int pw = 0; pw < PLAYER_MASK_WORDS; ++pw) {
            uint64_t lmask = srv->world->logged_in_mask.w[pw];
            while (lmask) {
#if defined(__GNUC__) || defined(__clang__)
                int bit = __builtin_ctzll(lmask);
#else
                int bit = 0;
                uint64_t tmp = lmask;
                while ((tmp & 1u) == 0u) { tmp >>= 1; ++bit; }
#endif
                lmask &= lmask - 1u;
                int i = (pw << 6) + bit;
                if (i >= srv->max_sessions) continue;
                GameSession* s = &srv->sessions[i];
                if (s->active && s->logged_in && !s->dead) {
                    s_online_slots[online_count++] = (uint16_t)i;
                }
            }
        }
    } else {
        for (int i = 0; i < srv->max_sessions; ++i) {
            GameSession* s = &srv->sessions[i];
            if (s->active && s->logged_in && !s->dead) {
                s_online_slots[online_count++] = (uint16_t)i;
            }
        }
    }

    int monsters_active = 0;
    uint16_t monster_homes_total = 0;
    if (srv->world) {
        monster_homes_total = srv->world->monster_home_count;
        for (int mw = 0; mw < MONSTER_MASK_WORDS; ++mw) {
            uint64_t mmask = srv->world->monster_active_mask[mw];
            if (mmask) {
                monsters_active += __builtin_popcountll(mmask);
            }
        }
    }

    int houses_total = houses_count();
    int houses_owned = houses_owned_count();

    uint32_t free_heap = 0;
    uint32_t free_psram = 0;
    const char* platform_name = "PC";
#if defined(ARDUINO) || defined(ESP32)
    free_heap = (uint32_t)ESP.getFreeHeap();
    free_psram = (uint32_t)ESP.getFreePsram();
    platform_name = "ESP32-S3";
#endif

    AiDirectorConfig ai_cfg;
    ai_director_get_config(&ai_cfg);
    int ai_online = ai_director_online_count(srv->world);
    uint32_t ai_next_sec = ai_director_next_join_remaining_sec(now);

    StrBuf jb;
    strbuf_init(&jb, json_body + 256, sizeof(json_body) - 256);
    strbuf_printf(&jb,
                  "{"
                  "\"server\":\"TibiaESP\","
                  "\"version\":\"7.72\","
                  "\"platform\":\"%s\","
                  "\"uptime_seconds\":%u,"
                  "\"player_count\":%d,"
                  "\"max_players\":%d,"
                  "\"monsters_active\":%d,"
                  "\"monsters_total\":%d,"
                  "\"monster_homes_total\":%u,"
                  "\"houses_total\":%d,"
                  "\"houses_owned\":%d,"
                  "\"free_heap\":%u,"
                  "\"free_psram\":%u,"
                  "\"ai_enabled\":%s,"
                  "\"ai_online\":%d,"
                  "\"ai_target\":%u,"
                  "\"ai_join_interval_sec\":%u,"
                  "\"ai_next_join_sec\":%u,"
                  "\"ai_city_logout\":%s,"
                  "\"ai_rook_kit\":%s,"
                  "\"sim_speed\":%u,"
                  "\"players\":[",
                  platform_name,
                  uptime_sec,
                  online_count,
                  srv->max_sessions,
                  monsters_active,
                  MAX_MONSTERS,
                  (unsigned)monster_homes_total,
                  houses_total,
                  houses_owned,
                  free_heap,
                  free_psram,
                  ai_cfg.enabled ? "true" : "false",
                  ai_online,
                  (unsigned)ai_cfg.target_online,
                  (unsigned)ai_cfg.join_interval_sec,
                  (unsigned)ai_next_sec,
                  ai_cfg.city_logout_enabled ? "true" : "false",
                  ai_cfg.rook_newbie_kit ? "true" : "false",
                  (unsigned)net_get_time_scale());

    int added = 0;
    for (int oi = 0; oi < online_count; ++oi) {
        GameSession* s = &srv->sessions[s_online_slots[oi]];
        {
            if (added > 0) {
                STRBUF_LIT(&jb, ",{\"name\":\"");
            } else {
                STRBUF_LIT(&jb, "{\"name\":\"");
            }
            strbuf_json_str(&jb, s->name);
            if (s->is_bot) {
                STRBUF_LIT(&jb, "\",\"is_bot\":true,\"goal\":\"");
            } else {
                STRBUF_LIT(&jb, "\",\"is_bot\":false,\"goal\":\"");
            }
            strbuf_json_str(&jb, ai_director_player_goal_label(s));
            STRBUF_LIT(&jb, "\",\"level\":");
            strbuf_u32(&jb, s->level);
            STRBUF_LIT(&jb, ",\"vocation\":\"");
            strbuf_append(&jb, get_vocation_name(s->vocation));
            STRBUF_LIT(&jb, "\",\"nationality\":\"");
            strbuf_append(&jb, player_nationality_code(s->nationality));
            STRBUF_LIT(&jb, "\",\"health\":");
            strbuf_u32(&jb, s->health);
            STRBUF_LIT(&jb, ",\"max_health\":");
            strbuf_u32(&jb, s->max_health);
            STRBUF_LIT(&jb, ",\"mana\":");
            strbuf_u32(&jb, s->mana);
            STRBUF_LIT(&jb, ",\"max_mana\":");
            strbuf_u32(&jb, s->max_mana);
            STRBUF_LIT(&jb, ",\"bank_balance\":");
            strbuf_u32(&jb, s->bank_balance);
            STRBUF_LIT(&jb, ",\"skull\":");
            strbuf_u32(&jb, s->skull);
            STRBUF_LIT(&jb, ",\"x\":");
            strbuf_u32(&jb, s->x);
            STRBUF_LIT(&jb, ",\"y\":");
            strbuf_u32(&jb, s->y);
            STRBUF_LIT(&jb, ",\"z\":");
            strbuf_u32(&jb, s->z);
            STRBUF_LIT(&jb, "}");
            added++;
        }
    }
    STRBUF_LIT(&jb, "]}");
    strbuf_finish(&jb);

    char header[256];
    int hlen = snprintf(header, sizeof(header),
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Type: application/json; charset=utf-8\r\n"
                        "Access-Control-Allow-Origin: *\r\n"
                        "Content-Length: %u\r\n"
                        "Connection: close\r\n\r\n",
                        (unsigned)jb.len);
    if (hlen > 0 && hlen <= 256) {
        char* full_resp = jb.buf - hlen;
        memcpy(full_resp, header, (size_t)hlen);
        net_send_all(client->sock, (const uint8_t*)full_resp, hlen + (int)jb.len, CLIENT_SEND_TIMEOUT_MS);
    } else {
        net_send_all(client->sock, (const uint8_t*)jb.buf, (int)jb.len, CLIENT_SEND_TIMEOUT_MS);
    }
    perf_add(PERF_HTTP_API, perf_now_us() - t0_perf);
}

static void handle_post_broadcast(HttpServer* srv, HttpClient* client, const char* body, int is_json_accept)
{
    char msg[160];
    msg[0] = '\0';

    if (!extract_json_string(body, "message", msg, sizeof(msg))) {
        extract_form_string(body, "message", msg, sizeof(msg));
    }

    if (msg[0] != '\0') {
        printf("[HTTP] Broadcast message: '%s'\n", msg);
        /* Coalesce red center warning (0x12) + white console event (0x14) into one packet per player */
        broadcast_server_message(srv->world, 0xFF, msg);
    }

    char resp[384];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));

    if (is_json_accept) {
        char jb[192];
        snprintf(jb, sizeof(jb), "{\"status\":\"ok\",\"broadcast\":\"%s\"}", msg);
        strbuf_printf(&sb,
                      "HTTP/1.1 200 OK\r\n"
                      "Content-Type: application/json; charset=utf-8\r\n"
                      "Access-Control-Allow-Origin: *\r\n"
                      "Content-Length: %u\r\n"
                      "Connection: close\r\n\r\n%s",
                      (unsigned)strlen(jb), jb);
    } else {
        strbuf_append(&sb,
                      "HTTP/1.1 303 See Other\r\n"
                      "Location: /\r\n"
                      "Content-Length: 0\r\n"
                      "Connection: close\r\n\r\n");
    }

    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}

static void handle_post_save(HttpServer* srv, HttpClient* client, int is_json_accept)
{
    int saved_count = 0;
    if (srv->world) {
        saved_count = game_world_server_save(srv->world);
    } else {
        houses_save();
    }
    printf("[HTTP] Complete Server Save finished (%d characters, houses & map saved)\n", saved_count);

    char resp[256];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));

    if (is_json_accept) {
        char jb[128];
        snprintf(jb, sizeof(jb), "{\"status\":\"ok\",\"saved_players\":%d,\"saved_houses\":true}", saved_count);
        strbuf_printf(&sb,
                      "HTTP/1.1 200 OK\r\n"
                      "Content-Type: application/json; charset=utf-8\r\n"
                      "Access-Control-Allow-Origin: *\r\n"
                      "Content-Length: %u\r\n"
                      "Connection: close\r\n\r\n%s",
                      (unsigned)strlen(jb), jb);
    } else {
        strbuf_append(&sb,
                      "HTTP/1.1 303 See Other\r\n"
                      "Location: /\r\n"
                      "Content-Length: 0\r\n"
                      "Connection: close\r\n\r\n");
    }

    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}

#if ENABLE_AI
/* AI director dashboard and LLM bridge (rookgaard_ai.inc). */
static void handle_get_ai(HttpServer* srv, HttpClient* client)
{
#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
    static char json_body[4096];
#else
    static char json_body[1048576];
#endif
    static AiPlayerTelemetry roster[MAX_PERSISTENT_AI_PLAYERS];

    uint32_t t0_perf = perf_now_us();
    uint32_t now = net_now_ms();
    AiDirectorConfig cfg;
    AiTelemetryStats stats;
    ai_director_get_config(&cfg);
    ai_director_get_stats(&stats);
    int online_cnt = ai_director_online_count(srv ? srv->world : 0);
    uint32_t next_sec = ai_director_next_join_remaining_sec(now);
    int roster_cnt = ai_director_get_roster(srv ? srv->world : 0, roster, MAX_PERSISTENT_AI_PLAYERS);

    StrBuf jb;
    strbuf_init(&jb, json_body + 256, sizeof(json_body) - 256);
    strbuf_printf(&jb,
                  "{"
                  "\"status\":\"ok\","
                  "\"enabled\":%s,"
                  "\"target_online\":%u,"
                  "\"online_count\":%d,"
                  "\"max_roster\":%d,"
                  "\"join_interval_sec\":%u,"
                  "\"next_join_sec\":%u,"
                  "\"city_logout_enabled\":%s,"
                  "\"rook_newbie_kit\":%s,"
                  "\"allow_oracle_mainland\":%s,"
                  "\"sim_speed\":%u,"
                  "\"stats\":{"
                  "\"npc_queue_joins\":%u,"
                  "\"npc_queue_waits\":%u,"
                  "\"npc_queue_served\":%u,"
                  "\"floor_pickups\":%u,"
                  "\"mine_claims\":%u,"
                  "\"mine_warnings\":%u,"
                  "\"mine_yields\":%u,"
                  "\"chat_replies\":%u,"
                  "\"llm_stub_requests\":%u,"
                  "\"llm_stub_replies\":%u,"
                  "\"trade_yells\":%u,"
                  "\"trade_channel_ads\":%u,"
                  "\"player_trades\":%u,"
                  "\"roam_trips\":%u,"
                  "\"oracle_graduations\":%u,"
                  "\"pk_attacks\":%u,"
                  "\"pk_kills\":%u,"
                  "\"pk_defenses\":%u,"
                  "\"pk_escapes\":%u,"
                  "\"bounty_kills\":%u"
                  "},"
                  "\"roster\":[",
                  cfg.enabled ? "true" : "false",
                  (unsigned)cfg.target_online,
                  online_cnt,
                  (int)MAX_PERSISTENT_AI_PLAYERS,
                  (unsigned)cfg.join_interval_sec,
                  (unsigned)next_sec,
                  cfg.city_logout_enabled ? "true" : "false",
                  cfg.rook_newbie_kit ? "true" : "false",
                  cfg.allow_oracle_mainland ? "true" : "false",
                  (unsigned)net_get_time_scale(),
                  (unsigned)stats.npc_queue_joins,
                  (unsigned)stats.npc_queue_waits,
                  (unsigned)stats.npc_queue_served,
                  (unsigned)stats.floor_pickups,
                  (unsigned)stats.mine_claims,
                  (unsigned)stats.mine_warnings,
                  (unsigned)stats.mine_yields,
                  (unsigned)stats.chat_replies,
                  (unsigned)stats.llm_stub_requests,
                  (unsigned)stats.llm_stub_replies,
                  (unsigned)stats.trade_yells,
                  (unsigned)stats.trade_channel_ads,
                  (unsigned)stats.player_trades,
                  (unsigned)stats.roam_trips,
                  (unsigned)stats.oracle_graduations,
                  (unsigned)stats.pk_attacks,
                  (unsigned)stats.pk_kills,
                  (unsigned)stats.pk_defenses,
                  (unsigned)stats.pk_escapes,
                  (unsigned)stats.bounty_kills);

    for (int i = 0; i < roster_cnt; ++i) {
        const AiPlayerTelemetry* r = &roster[i];
        if (i > 0) {
            STRBUF_LIT(&jb, ",{\"roster_index\":");
        } else {
            STRBUF_LIT(&jb, "{\"roster_index\":");
        }
        strbuf_u32(&jb, r->roster_index);
        STRBUF_LIT(&jb, ",\"account\":");
        strbuf_u32(&jb, r->account_number);
        STRBUF_LIT(&jb, ",\"name\":\"");
        strbuf_json_str(&jb, r->name);
        if (r->online) {
            STRBUF_LIT(&jb, "\",\"online\":true,\"level\":");
        } else {
            STRBUF_LIT(&jb, "\",\"online\":false,\"level\":");
        }
        strbuf_u32(&jb, r->level);
        STRBUF_LIT(&jb, ",\"vocation\":\"");
        strbuf_append(&jb, get_vocation_name(r->vocation));
        STRBUF_LIT(&jb, "\",\"nationality\":\"");
        strbuf_append(&jb, r->nationality_code[0] ? r->nationality_code : player_nationality_code(r->nationality));
        if (r->is_rookstayer) {
            STRBUF_LIT(&jb, "\",\"is_rookstayer\":true,\"queue_pos\":");
        } else {
            STRBUF_LIT(&jb, "\",\"is_rookstayer\":false,\"queue_pos\":");
        }
        strbuf_u32(&jb, r->queue_pos);
        STRBUF_LIT(&jb, ",\"health\":");
        strbuf_u32(&jb, r->health);
        STRBUF_LIT(&jb, ",\"max_health\":");
        strbuf_u32(&jb, r->max_health);
        STRBUF_LIT(&jb, ",\"food_seconds\":");
        strbuf_u32(&jb, r->food_seconds);
        STRBUF_LIT(&jb, ",\"food_items\":");
        strbuf_u32(&jb, r->food_items);
        STRBUF_LIT(&jb, ",\"gold\":");
        strbuf_u32(&jb, r->gold);
        STRBUF_LIT(&jb, ",\"bank_balance\":");
        strbuf_u32(&jb, r->bank_balance);
        STRBUF_LIT(&jb, ",\"eq_score\":");
        strbuf_u32(&jb, r->eq_score);
        STRBUF_LIT(&jb, ",\"weapon_id\":");
        strbuf_u32(&jb, r->weapon_id);
        STRBUF_LIT(&jb, ",\"shield_id\":");
        strbuf_u32(&jb, r->shield_id);
        STRBUF_LIT(&jb, ",\"armor\":");
        strbuf_u32(&jb, r->total_armor);
        STRBUF_LIT(&jb, ",\"skull\":");
        strbuf_u32(&jb, r->skull);
        if (r->in_party) {
            STRBUF_LIT(&jb, ",\"in_party\":true,\"x\":");
        } else {
            STRBUF_LIT(&jb, ",\"in_party\":false,\"x\":");
        }
        strbuf_u32(&jb, r->x);
        STRBUF_LIT(&jb, ",\"y\":");
        strbuf_u32(&jb, r->y);
        STRBUF_LIT(&jb, ",\"z\":");
        strbuf_u32(&jb, r->z);
        STRBUF_LIT(&jb, ",\"goal_id\":");
        strbuf_u32(&jb, r->goal);
        STRBUF_LIT(&jb, ",\"goal\":\"");
        strbuf_json_str(&jb, r->goal_name);
        STRBUF_LIT(&jb, "\",\"zone\":\"");
        strbuf_json_str(&jb, r->zone_name);
        STRBUF_LIT(&jb, "\",\"status_text\":\"");
        strbuf_json_str(&jb, r->status_text);
        STRBUF_LIT(&jb, "\"}");
    }
    STRBUF_LIT(&jb, "]}");
    strbuf_finish(&jb);

    char header[256];
    int hlen = snprintf(header, sizeof(header),
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Type: application/json; charset=utf-8\r\n"
                        "Access-Control-Allow-Origin: *\r\n"
                        "Content-Length: %u\r\n"
                        "Connection: close\r\n\r\n",
                        (unsigned)jb.len);
    if (hlen > 0 && hlen <= 256) {
        char* full_resp = jb.buf - hlen;
        memcpy(full_resp, header, (size_t)hlen);
        net_send_all(client->sock, (const uint8_t*)full_resp, hlen + (int)jb.len, CLIENT_SEND_TIMEOUT_MS);
    } else {
        net_send_all(client->sock, (const uint8_t*)jb.buf, (int)jb.len, CLIENT_SEND_TIMEOUT_MS);
    }
    perf_add(PERF_HTTP_API, perf_now_us() - t0_perf);
}

static void extract_int_field_any(const char* body, const char* key1, const char* key2, int64_t* out_val, int* out_found)
{
    if (extract_json_int64(body, key1, out_val) ||
        (key2 && extract_json_int64(body, key2, out_val))) {
        *out_found = 1;
        return;
    }
    char buf[32];
    if (extract_form_string(body, key1, buf, sizeof(buf)) ||
        (key2 && extract_form_string(body, key2, buf, sizeof(buf)))) {
        if (strcmp(buf, "true") == 0) *out_val = 1;
        else if (strcmp(buf, "false") == 0) *out_val = 0;
        else *out_val = (int64_t)strtoll(buf, 0, 10);
        *out_found = 1;
    }
}

static void handle_post_ai_config(HttpServer* srv, HttpClient* client, const char* body)
{
    AiDirectorConfig cfg;
    ai_director_get_config(&cfg);

    int64_t val = 0;
    int found = 0;
    found = 0; extract_int_field_any(body, "enabled", 0, &val, &found);
    if (found) cfg.enabled = (uint8_t)(val != 0);

    found = 0; extract_int_field_any(body, "target_online", "target", &val, &found);
    if (found) {
        if (val < 0) val = 0;
        if (val > MAX_PERSISTENT_AI_PLAYERS) val = MAX_PERSISTENT_AI_PLAYERS;
        cfg.target_online = (uint16_t)val;
    }

    found = 0; extract_int_field_any(body, "join_interval_sec", "interval", &val, &found);
    if (found) {
        if (val < 1) val = 1;
        if (val > 3600) val = 3600;
        cfg.join_interval_sec = (uint16_t)val;
    }

    found = 0; extract_int_field_any(body, "city_logout_enabled", "city_logout", &val, &found);
    if (found) cfg.city_logout_enabled = (uint8_t)(val != 0);

    found = 0; extract_int_field_any(body, "rook_newbie_kit", "rook_kit", &val, &found);
    if (found) cfg.rook_newbie_kit = (uint8_t)(val != 0);

    found = 0; extract_int_field_any(body, "allow_oracle_mainland", "allow_oracle", &val, &found);
    if (found) cfg.allow_oracle_mainland = (uint8_t)(val != 0);

    found = 0; extract_int_field_any(body, "sim_speed", "speed", &val, &found);
    if (found) {
        if (val < 1) val = 1;
        if (val > 100) val = 100;
        net_set_time_scale((uint32_t)val);
    }

    uint32_t now = net_now_ms();
    if (srv && srv->world) {
        ai_director_set_config(srv->world, &cfg, now);
    }
    ai_director_get_config(&cfg);
    int online_cnt = ai_director_online_count(srv ? srv->world : 0);
    uint32_t next_sec = ai_director_next_join_remaining_sec(now);

    char jb[360];
    snprintf(jb, sizeof(jb),
             "{\"status\":\"ok\",\"enabled\":%s,\"target_online\":%u,\"online_count\":%d,"
             "\"join_interval_sec\":%u,\"next_join_sec\":%u,\"city_logout_enabled\":%s,"
             "\"rook_newbie_kit\":%s,\"allow_oracle_mainland\":%s,\"sim_speed\":%u}",
             cfg.enabled ? "true" : "false",
             (unsigned)cfg.target_online,
             online_cnt,
             (unsigned)cfg.join_interval_sec,
             (unsigned)next_sec,
             cfg.city_logout_enabled ? "true" : "false",
             cfg.rook_newbie_kit ? "true" : "false",
             cfg.allow_oracle_mainland ? "true" : "false",
             (unsigned)net_get_time_scale());

    char resp[512];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));
    strbuf_printf(&sb,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json; charset=utf-8\r\n"
                  "Access-Control-Allow-Origin: *\r\n"
                  "Content-Length: %u\r\n"
                  "Connection: close\r\n\r\n%s",
                  (unsigned)strlen(jb), jb);
    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}

static void handle_post_ai_spawn_now(HttpServer* srv, HttpClient* client)
{
    uint32_t now = net_now_ms();
    int spawned = (srv && srv->world) ? ai_director_spawn_next_now(srv->world, now) : 0;
    int online_cnt = ai_director_online_count(srv ? srv->world : 0);
    uint32_t next_sec = ai_director_next_join_remaining_sec(now);

    char jb[192];
    snprintf(jb, sizeof(jb),
             "{\"status\":\"ok\",\"spawned\":%s,\"online_count\":%d,\"next_join_sec\":%u}",
             spawned ? "true" : "false", online_cnt, (unsigned)next_sec);
    char resp[384];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));
    strbuf_printf(&sb,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json; charset=utf-8\r\n"
                  "Access-Control-Allow-Origin: *\r\n"
                  "Content-Length: %u\r\n"
                  "Connection: close\r\n\r\n%s",
                  (unsigned)strlen(jb), jb);
    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}

static void handle_post_ai_wipe(HttpServer* srv, HttpClient* client)
{
    uint32_t now = net_now_ms();
    int wiped = (srv && srv->world) ? ai_director_fresh_wipe_world(srv->world, now) : 0;
    int online_cnt = ai_director_online_count(srv ? srv->world : 0);
    uint32_t next_sec = ai_director_next_join_remaining_sec(now);

    char jb[192];
    snprintf(jb, sizeof(jb),
             "{\"status\":\"ok\",\"wiped\":%s,\"online_count\":%d,\"next_join_sec\":%u}",
             wiped ? "true" : "false", online_cnt, (unsigned)next_sec);
    char resp[384];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));
    strbuf_printf(&sb,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json; charset=utf-8\r\n"
                  "Access-Control-Allow-Origin: *\r\n"
                  "Content-Length: %u\r\n"
                  "Connection: close\r\n\r\n%s",
                  (unsigned)strlen(jb), jb);
    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}

static void handle_get_ai_llm(HttpClient* client)
{
    AiLlmChatRequest reqs[AI_LLM_QUEUE_CAP];
    int count = ai_chat_poll_llm_requests(reqs, AI_LLM_QUEUE_CAP);

    static char s_llm_resp_buf[8192];
    StrBuf jb;
    strbuf_init(&jb, s_llm_resp_buf + 256, sizeof(s_llm_resp_buf) - 256);
    strbuf_printf(&jb, "{\"status\":\"ok\",\"pending_count\":%d,\"requests\":[", count);
    for (int i = 0; i < count; ++i) {
        const AiLlmChatRequest* q = &reqs[i];
        if (i > 0) strbuf_append(&jb, ",");
        char esc_bot[64], esc_spk[64], esc_goal[48], esc_zone[64], esc_txt[340];
        json_escape_into(esc_bot, sizeof(esc_bot), q->bot_name);
        json_escape_into(esc_spk, sizeof(esc_spk), q->speaker_name);
        json_escape_into(esc_goal, sizeof(esc_goal), q->goal);
        json_escape_into(esc_zone, sizeof(esc_zone), q->zone);
        json_escape_into(esc_txt, sizeof(esc_txt), q->text);
        strbuf_printf(&jb,
                      "{\"request_id\":%u,\"bot_name\":\"%s\",\"speaker_name\":\"%s\","
                      "\"talk_type\":%u,\"channel_id\":%u,\"level\":%u,\"vocation\":\"%s\","
                      "\"nationality\":\"%s\","
                      "\"goal\":\"%s\",\"zone\":\"%s\",\"x\":%u,\"y\":%u,\"z\":%u,\"text\":\"%s\"}",
                      (unsigned)q->request_id, esc_bot, esc_spk,
                      (unsigned)q->talk_type, (unsigned)q->channel_id,
                      (unsigned)q->level, get_vocation_name(q->vocation),
                      q->nationality_code[0] ? q->nationality_code : player_nationality_code(q->nationality),
                      esc_goal, esc_zone,
                      (unsigned)q->x, (unsigned)q->y, (unsigned)q->z, esc_txt);
    }
    strbuf_append(&jb, "]}");

    char header[256];
    int hlen = snprintf(header, sizeof(header),
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Type: application/json; charset=utf-8\r\n"
                        "Access-Control-Allow-Origin: *\r\n"
                        "Content-Length: %u\r\n"
                        "Connection: close\r\n\r\n",
                        (unsigned)jb.len);
    if (hlen > 0 && hlen <= 256) {
        char* full_resp = jb.buf - hlen;
        memcpy(full_resp, header, (size_t)hlen);
        net_send_all(client->sock, (const uint8_t*)full_resp, hlen + (int)jb.len, CLIENT_SEND_TIMEOUT_MS);
    } else {
        net_send_all(client->sock, (const uint8_t*)jb.buf, (int)jb.len, CLIENT_SEND_TIMEOUT_MS);
    }
}

static void handle_post_ai_llm(HttpClient* client, const char* body)
{
    int64_t req_id = 0;
    extract_json_int64(body, "request_id", &req_id);
    char bot_name[32];
    char reply[160];
    bot_name[0] = '\0';
    reply[0] = '\0';
    if (!extract_json_string(body, "bot_name", bot_name, sizeof(bot_name))) {
        extract_json_string(body, "bot", bot_name, sizeof(bot_name));
    }
    if (!extract_json_string(body, "reply", reply, sizeof(reply))) {
        extract_json_string(body, "text", reply, sizeof(reply));
    }
    int ok = ai_chat_submit_llm_reply(req_id > 0 ? (uint32_t)req_id : 0u, bot_name, reply);

    char jb[160];
    snprintf(jb, sizeof(jb),
             "{\"status\":\"ok\",\"accepted\":%s,\"request_id\":%u}",
             ok ? "true" : "false", req_id > 0 ? (unsigned)req_id : 0u);
    char resp[320];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));
    strbuf_printf(&sb,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json; charset=utf-8\r\n"
                  "Access-Control-Allow-Origin: *\r\n"
                  "Content-Length: %u\r\n"
                  "Connection: close\r\n\r\n%s",
                  (unsigned)strlen(jb), jb);
    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}

static void handle_post_ai_preset(HttpServer* srv, HttpClient* client, const char* body)
{
    char mode[24];
    char city[24];
    mode[0] = '\0';
    city[0] = '\0';
    if (!extract_json_string(body, "mode", mode, sizeof(mode))) {
        extract_form_string(body, "mode", mode, sizeof(mode));
    }
    if (!extract_json_string(body, "city", city, sizeof(city))) {
        extract_form_string(body, "city", city, sizeof(city));
    }
    if (!city[0]) {
        snprintf(city, sizeof(city), "all");
    }
    int count = srv && srv->world
        ? ai_director_apply_preset(srv->world, mode, city, net_now_ms()) : 0;

    char jb[192];
    snprintf(jb, sizeof(jb),
             "{\"status\":%s,\"mode\":\"%s\",\"city\":\"%s\",\"configured\":%d}",
             count > 0 ? "\"ok\"" : "\"error\"", mode, city, count);
    char resp[360];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));
    strbuf_printf(&sb,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json; charset=utf-8\r\n"
                  "Access-Control-Allow-Origin: *\r\n"
                  "Content-Length: %u\r\n"
                  "Connection: close\r\n\r\n%s",
                  (unsigned)strlen(jb), jb);
    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}
#endif /* ENABLE_AI */

static void handle_post_raid(HttpServer* srv, HttpClient* client, const char* body)
{
    char raid_name[32];
    raid_name[0] = '\0';
    if (!extract_json_string(body, "raid", raid_name, sizeof(raid_name)) &&
        !extract_json_string(body, "name", raid_name, sizeof(raid_name))) {
        extract_form_string(body, "raid", raid_name, sizeof(raid_name));
    }
    int ok = 0;
    if (raid_name[0] != '\0' && srv->world) {
        ok = trigger_world_raid(srv->world, raid_name, net_now_ms());
    }
    char jb[128];
    snprintf(jb, sizeof(jb), "{\"status\":\"ok\",\"raid\":\"%s\",\"triggered\":%s}",
             raid_name, ok ? "true" : "false");
    char resp[256];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));
    strbuf_printf(&sb,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json; charset=utf-8\r\n"
                  "Access-Control-Allow-Origin: *\r\n"
                  "Content-Length: %u\r\n"
                  "Connection: close\r\n\r\n%s",
                  (unsigned)strlen(jb), jb);
    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}

static void handle_post_player(HttpServer* srv, HttpClient* client, const char* body)
{
    char name[32];
    name[0] = '\0';
    if (!extract_json_string(body, "name", name, sizeof(name))) {
        extract_form_string(body, "name", name, sizeof(name));
    }
    int64_t level = 0, vocation = -1, bank_balance = -1, x = 0, y = 0, z = -1;
    extract_json_int64(body, "level", &level);
    extract_json_int64(body, "vocation", &vocation);
    extract_json_int64(body, "bank_balance", &bank_balance);
    extract_json_int64(body, "x", &x);
    extract_json_int64(body, "y", &y);
    extract_json_int64(body, "z", &z);

    int ok = 0;
    if (name[0] != '\0' && srv->world) {
        ok = game_world_admin_update_player(srv->world, name,
                                            (int)level, (int)vocation,
                                            bank_balance,
                                            (int)x, (int)y, (int)z);
    }
    char jb[128];
    snprintf(jb, sizeof(jb), "{\"status\":\"ok\",\"name\":\"%s\",\"updated\":%s}",
             name, ok ? "true" : "false");
    char resp[256];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));
    strbuf_printf(&sb,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json; charset=utf-8\r\n"
                  "Access-Control-Allow-Origin: *\r\n"
                  "Content-Length: %u\r\n"
                  "Connection: close\r\n\r\n%s",
                  (unsigned)strlen(jb), jb);
    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}

static void handle_post_register(HttpServer* srv, HttpClient* client, const char* body)
{
    int64_t acc_num = 0;
    if (!extract_json_int64(body, "account", &acc_num)) {
        char acc_str[32];
        if (extract_form_string(body, "account", acc_str, sizeof(acc_str))) {
            acc_num = strtoll(acc_str, 0, 10);
        }
    }
    char password[32];
    password[0] = '\0';
    if (!extract_json_string(body, "password", password, sizeof(password))) {
        extract_form_string(body, "password", password, sizeof(password));
    }
    char name[32];
    name[0] = '\0';
    if (!extract_json_string(body, "name", name, sizeof(name)) &&
        !extract_json_string(body, "character", name, sizeof(name))) {
        if (!extract_form_string(body, "name", name, sizeof(name))) {
            extract_form_string(body, "character", name, sizeof(name));
        }
    }

    char err[128];
    err[0] = '\0';
    const AccountRecord* rec = 0;
    if (acc_num < 1 || acc_num > (int64_t)0xFFFFFFFFu) {
        /* never let an out-of-range number wrap onto an existing account */
        snprintf(err, sizeof(err), "Account number must be between 1 and 4294967295.");
    } else if (npc_catalog_find_name(name) || monster_catalog_find_name(name)) {
        snprintf(err, sizeof(err), "This name belongs to a creature of the world.");
    } else {
        rec = account_create((uint32_t)acc_num, password, name, err, sizeof(err));
    }
    if (rec && srv && srv->world) {
        initialize_character(srv->world, rec->player_index);
        player_store_save(srv->world, rec->player_index);
    }

    char jb[256];
    if (rec) {
        snprintf(jb, sizeof(jb),
                 "{\"status\":\"ok\",\"created\":true,\"account\":%u,\"character\":\"%s\",\"creature_id\":%u}",
                 (unsigned)rec->number, rec->character, (unsigned)rec->creature_id);
    } else {
        snprintf(jb, sizeof(jb),
                 "{\"status\":\"error\",\"created\":false,\"error\":\"%s\"}",
                 err[0] ? err : "Invalid registration parameters.");
    }
    char resp[384];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));
    strbuf_printf(&sb,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json; charset=utf-8\r\n"
                  "Access-Control-Allow-Origin: *\r\n"
                  "Content-Length: %u\r\n"
                  "Connection: close\r\n\r\n%s",
                  (unsigned)strlen(jb), jb);
    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}

#if ENABLE_AI
/* World snapshots live in rookgaard_ai.inc with the AI. */
static void handle_get_snapshots(HttpClient* client)
{
    char names[64][48];
    int count = game_world_snapshot_list(names, 64);

    static char s_snap_buf[4096];
    StrBuf jb;
    strbuf_init(&jb, s_snap_buf + 256, sizeof(s_snap_buf) - 256);
    strbuf_printf(&jb, "{\"status\":\"ok\",\"count\":%d,\"snapshots\":[", count);
    for (int i = 0; i < count; ++i) {
        if (i > 0) STRBUF_LIT(&jb, ",");
        STRBUF_LIT(&jb, "\"");
        strbuf_json_str(&jb, names[i]);
        STRBUF_LIT(&jb, "\"");
    }
    STRBUF_LIT(&jb, "]}");
    strbuf_finish(&jb);

    char header[256];
    int hlen = snprintf(header, sizeof(header),
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Type: application/json; charset=utf-8\r\n"
                        "Access-Control-Allow-Origin: *\r\n"
                        "Content-Length: %u\r\n"
                        "Connection: close\r\n\r\n",
                        (unsigned)jb.len);
    if (hlen > 0 && hlen <= 256) {
        char* full_resp = jb.buf - hlen;
        memcpy(full_resp, header, (size_t)hlen);
        net_send_all(client->sock, (const uint8_t*)full_resp, hlen + (int)jb.len, CLIENT_SEND_TIMEOUT_MS);
    } else {
        net_send_all(client->sock, (const uint8_t*)jb.buf, (int)jb.len, CLIENT_SEND_TIMEOUT_MS);
    }
}

static void handle_post_snapshot_save(HttpServer* srv, HttpClient* client, const char* body)
{
    char name[48];
    name[0] = '\0';
    if (!extract_json_string(body, "name", name, sizeof(name)) &&
        !extract_json_string(body, "snapshot", name, sizeof(name))) {
        if (!extract_form_string(body, "name", name, sizeof(name))) {
            extract_form_string(body, "snapshot", name, sizeof(name));
        }
    }
    int copied = (srv && srv->world && name[0])
        ? game_world_snapshot_save(srv->world, name) : 0;

    char esc_name[64];
    json_escape_into(esc_name, sizeof(esc_name), name);
    char jb[256];
    snprintf(jb, sizeof(jb),
             "{\"status\":%s,\"saved\":%s,\"snapshot\":\"%s\",\"copied_files\":%d}",
             copied > 0 ? "\"ok\"" : "\"error\"",
             copied > 0 ? "true" : "false",
             esc_name, copied);
    char resp[420];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));
    strbuf_printf(&sb,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json; charset=utf-8\r\n"
                  "Access-Control-Allow-Origin: *\r\n"
                  "Content-Length: %u\r\n"
                  "Connection: close\r\n\r\n%s",
                  (unsigned)strlen(jb), jb);
    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}

static void handle_post_snapshot_restore(HttpServer* srv, HttpClient* client, const char* body, int allow_live_reload)
{
    char name[48];
    name[0] = '\0';
    if (!extract_json_string(body, "name", name, sizeof(name)) &&
        !extract_json_string(body, "snapshot", name, sizeof(name))) {
        if (!extract_form_string(body, "name", name, sizeof(name))) {
            extract_form_string(body, "snapshot", name, sizeof(name));
        }
    }

    int ok = 0;
    if (srv && srv->world) {
        if (name[0]) {
            ok = game_world_snapshot_restore(srv->world, name);
        } else if (allow_live_reload) {
            ok = game_world_live_reload(srv->world);
        }
    }
    int online_ai = (srv && srv->world) ? ai_director_online_count(srv->world) : 0;

    char esc_name[64];
    json_escape_into(esc_name, sizeof(esc_name), name);
    char jb[256];
    snprintf(jb, sizeof(jb),
             "{\"status\":%s,\"restored\":%s,\"loaded\":%s,\"snapshot\":\"%s\",\"online_ai\":%d}",
             ok ? "\"ok\"" : "\"error\"",
             ok ? "true" : "false",
             ok ? "true" : "false",
             esc_name, online_ai);
    char resp[420];
    StrBuf sb;
    strbuf_init(&sb, resp, sizeof(resp));
    strbuf_printf(&sb,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json; charset=utf-8\r\n"
                  "Access-Control-Allow-Origin: *\r\n"
                  "Content-Length: %u\r\n"
                  "Connection: close\r\n\r\n%s",
                  (unsigned)strlen(jb), jb);
    net_send_all(client->sock, (const uint8_t*)sb.buf, (int)sb.len, CLIENT_SEND_TIMEOUT_MS);
}
#endif /* ENABLE_AI */

static void handle_not_found(HttpClient* client)
{
    const char* resp =
        "HTTP/1.1 404 Not Found\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: 13\r\n"
        "Connection: close\r\n\r\n"
        "404 Not Found";
    net_send_all(client->sock, (const uint8_t*)resp, (int)strlen(resp), CLIENT_SEND_TIMEOUT_MS);
}

static void handle_no_content(HttpClient* client)
{
    const char* resp =
        "HTTP/1.1 204 No Content\r\n"
        "Content-Length: 0\r\n"
        "Connection: close\r\n\r\n";
    net_send_all(client->sock, (const uint8_t*)resp, (int)strlen(resp), CLIENT_SEND_TIMEOUT_MS);
}

void http_server_client_readable(HttpServer* srv, int client_idx)
{
    if (client_idx < 0 || client_idx >= HTTP_SERVER_MAX_CLIENTS) return;
    HttpClient* client = &srv->clients[client_idx];
    if (!client->active) return;

    int capacity = (int)sizeof(client->buffer) - 1 - client->used;
    if (capacity <= 0) {
        http_client_close(client);
        return;
    }

    int received = net_recv_some(client->sock, (uint8_t*)client->buffer + client->used, capacity);
    if (received <= 0) {
        http_client_close(client);
        return;
    }
    client->used += received;
    client->buffer[client->used] = '\0';

    /* Check if header section is completely received */
    const char* body = strstr(client->buffer, "\r\n\r\n");
    if (!body) {
        body = strstr(client->buffer, "\n\n");
        if (body) {
            body += 2;
        }
    } else {
        body += 4;
    }

    if (!body) {
        /* Incomplete request headers; wait for next read or timeout */
        return;
    }

    /* For POST requests, ensure full body defined by Content-Length has arrived */
    if (strncmp(client->buffer, "POST", 4) == 0) {
        const char* cl_header = strstr(client->buffer, "Content-Length:");
        if (!cl_header) cl_header = strstr(client->buffer, "content-length:");
        if (cl_header) {
            int cl = atoi(cl_header + 15);
            int body_received = (int)(client->used - (uint16_t)(body - client->buffer));
            if (body_received < cl) {
                return; /* Wait for complete body */
            }
        }
    }

    /* Parse request method and path */
    char method[16];
    char path[128];
    method[0] = '\0';
    path[0] = '\0';
    sscanf(client->buffer, "%15s %127s", method, path);

    int is_json_accept = (strstr(client->buffer, "application/json") != 0);

    if (strcmp(method, "GET") == 0) {
        if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
            handle_get_root(client);
        } else if (strcmp(path, "/api/status") == 0 || strcmp(path, "/status") == 0) {
            handle_get_status(srv, client);
#if ENABLE_AI
        } else if (strcmp(path, "/api/ai") == 0) {
            handle_get_ai(srv, client);
        } else if (strcmp(path, "/api/ai/llm") == 0) {
            handle_get_ai_llm(client);
        } else if (strcmp(path, "/api/snapshots") == 0) {
            handle_get_snapshots(client);
#endif
        } else if (strncmp(path, "/api/perf", 9) == 0 && (path[9] == 0 || path[9] == '?')) {
            handle_get_perf(client, strstr(path, "reset=1") != 0);
        } else if (strcmp(path, "/favicon.ico") == 0) {
            handle_no_content(client);
        } else {
            handle_not_found(client);
        }
    } else if (strcmp(method, "POST") == 0) {
        if (strcmp(path, "/api/broadcast") == 0) {
            handle_post_broadcast(srv, client, body, is_json_accept);
        } else if (strcmp(path, "/api/save") == 0) {
            handle_post_save(srv, client, is_json_accept);
#if ENABLE_AI
        } else if (strcmp(path, "/api/load") == 0) {
            handle_post_snapshot_restore(srv, client, body, 1);
        } else if (strcmp(path, "/api/restore") == 0 || strcmp(path, "/api/snapshot/restore") == 0) {
            handle_post_snapshot_restore(srv, client, body, 0);
        } else if (strcmp(path, "/api/snapshot/save") == 0) {
            handle_post_snapshot_save(srv, client, body);
#endif
        } else if (strcmp(path, "/api/raid") == 0) {
            handle_post_raid(srv, client, body);
        } else if (strcmp(path, "/api/player") == 0) {
            handle_post_player(srv, client, body);
        } else if (strcmp(path, "/api/register") == 0) {
            handle_post_register(srv, client, body);
#if ENABLE_AI
        } else if (strcmp(path, "/api/ai/config") == 0) {
            handle_post_ai_config(srv, client, body);
        } else if (strcmp(path, "/api/ai/spawn_now") == 0) {
            handle_post_ai_spawn_now(srv, client);
        } else if (strcmp(path, "/api/ai/wipe") == 0) {
            handle_post_ai_wipe(srv, client);
        } else if (strcmp(path, "/api/ai/preset") == 0) {
            handle_post_ai_preset(srv, client, body);
        } else if (strcmp(path, "/api/ai/llm") == 0) {
            handle_post_ai_llm(client, body);
#endif
        } else {
            handle_not_found(client);
        }
    } else {
        handle_not_found(client);
    }

    http_client_close(client);
}

void http_server_tick(HttpServer* srv, uint32_t now_ms)
{
    for (int i = 0; i < HTTP_SERVER_MAX_CLIENTS; ++i) {
        HttpClient* c = &srv->clients[i];
        if (c->active && (int32_t)(now_ms - c->deadline_ms) >= 0) {
            http_client_close(c);
        }
    }
}

int http_server_get_socks(const HttpServer* srv, net_sock* out_socks, int* out_client_indices, int max_socks)
{
    if (!srv) return 0;
    int count = 0;
    for (int i = 0; i < HTTP_SERVER_MAX_CLIENTS && count < max_socks; ++i) {
        if (srv->clients[i].active && srv->clients[i].sock != NET_INVALID_SOCK) {
            out_socks[count] = srv->clients[i].sock;
            if (out_client_indices) {
                out_client_indices[count] = i;
            }
            count++;
        }
    }
    return count;
}
