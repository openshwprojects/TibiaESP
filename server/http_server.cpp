/*
 * http_server.cpp - Embedded HTTP web dashboard and monitoring server.
 *
 * Lightweight, non-blocking, zero-allocation HTTP server for ESP32 and PC.
 */
#include "http_server.h"
#include "player_store.h"
#include "houses.h"
#include "perf.h"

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
".container { max-width: 1020px; margin: 0 auto; }\n"
"header { display: flex; align-items: center; justify-content: space-between; border-bottom: 2px solid #28303d; padding-bottom: 15px; margin-bottom: 25px; }\n"
"h1 { color: #f0c040; font-size: 24px; letter-spacing: 1px; }\n"
".badge { display: inline-flex; align-items: center; background: #1b382b; color: #4ade80; padding: 5px 12px; border-radius: 12px; font-size: 13px; font-weight: bold; border: 1px solid #235d3d; }\n"
".badge::before { content: \"\"; width: 8px; height: 8px; background: #4ade80; border-radius: 50%; display: inline-block; margin-right: 8px; box-shadow: 0 0 8px #4ade80; }\n"
".grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(155px, 1fr)); gap: 15px; margin-bottom: 25px; }\n"
".card { background: #1a202c; border: 1px solid #2d3748; border-radius: 8px; padding: 15px; }\n"
".card-title { font-size: 12px; color: #8b949e; text-transform: uppercase; margin-bottom: 6px; }\n"
".card-val { font-size: 20px; font-weight: bold; color: #ffffff; }\n"
".section { background: #1a202c; border: 1px solid #2d3748; border-radius: 8px; padding: 20px; margin-bottom: 25px; }\n"
"h2 { font-size: 18px; color: #e2e8f0; margin-bottom: 15px; border-bottom: 1px solid #2d3748; padding-bottom: 8px; }\n"
"table { width: 100%; border-collapse: collapse; margin-top: 10px; }\n"
"th, td { text-align: left; padding: 10px; border-bottom: 1px solid #2d3748; font-size: 14px; }\n"
"th { color: #8b949e; font-weight: 600; }\n"
"tr:hover { background: #222938; }\n"
".bar-wrap { background: #2d3748; border-radius: 4px; height: 8px; width: 70px; overflow: hidden; display: inline-block; vertical-align: middle; margin-right: 6px; }\n"
".bar-hp { background: #22c55e; height: 100%; }\n"
".bar-mana { background: #3b82f6; height: 100%; }\n"
".form-row { display: flex; flex-wrap: wrap; gap: 10px; margin-top: 10px; }\n"
"input[type=\"text\"], input[type=\"number\"], select { flex: 1; min-width: 110px; background: #0f1319; border: 1px solid #2d3748; color: #fff; padding: 10px 12px; border-radius: 6px; font-size: 14px; }\n"
"input:focus, select:focus { outline: none; border-color: #f0c040; }\n"
"button { background: #f0c040; color: #000; font-weight: bold; border: none; padding: 10px 18px; border-radius: 6px; cursor: pointer; transition: background 0.2s; }\n"
"button:hover { background: #ffd768; }\n"
".btn-save { background: #3b82f6; color: #fff; }\n"
".btn-save:hover { background: #60a5fa; }\n"
".btn-raid { background: #dc2626; color: #fff; }\n"
".btn-raid:hover { background: #ef4444; }\n"
".toast { margin-top: 10px; font-size: 14px; display: none; padding: 8px 12px; border-radius: 6px; }\n"
".toast-success { background: #1b382b; color: #4ade80; border: 1px solid #235d3d; }\n"
".voc-badge { padding: 2px 8px; border-radius: 4px; font-size: 12px; font-weight: 600; background: #2d3748; color: #f0c040; }\n"
"#world-radar { width: 100%; height: 240px; background: #0b111e; border: 1px solid #2d3748; border-radius: 6px; display: block; }\n"
"</style>\n"
"</head>\n"
"<body>\n"
"<div class=\"container\">\n"
"  <header>\n"
"    <div>\n"
"      <h1>TibiaESP Server Dashboard 2.0</h1>\n"
"      <small style=\"color:#8b949e\">Tibia 7.72 Classic MMORPG Engine</small>\n"
"    </div>\n"
"    <div class=\"badge\">ONLINE</div>\n"
"  </header>\n"
"  <div class=\"grid\">\n"
"    <div class=\"card\"><div class=\"card-title\">Platform</div><div class=\"card-val\" id=\"val-platform\">Loading...</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Uptime</div><div class=\"card-val\" id=\"val-uptime\">0s</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Players Online</div><div class=\"card-val\" id=\"val-players\">0 / 8</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Active Monsters</div><div class=\"card-val\" id=\"val-monsters\">0 / 200</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Spawn Homes</div><div class=\"card-val\" id=\"val-spawns\">0</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Houses</div><div class=\"card-val\" id=\"val-houses\">0 / 0</div></div>\n"
"    <div class=\"card\"><div class=\"card-title\">Memory</div><div class=\"card-val\" id=\"val-memory\">N/A</div></div>\n"
"  </div>\n"
"  <div class=\"section\">\n"
"    <h2>Live World Radar</h2>\n"
"    <canvas id=\"world-radar\" width=\"960\" height=\"240\"></canvas>\n"
"  </div>\n"
"  <div class=\"section\">\n"
"    <h2>Online Players</h2>\n"
"    <div style=\"overflow-x:auto\">\n"
"      <table>\n"
"        <thead>\n"
"          <tr><th>Name</th><th>Level</th><th>Vocation</th><th>Health</th><th>Mana</th><th>Bank</th><th>Position (X, Y, Z)</th></tr>\n"
"        </thead>\n"
"        <tbody id=\"player-table\">\n"
"          <tr><td colspan=\"7\" style=\"text-align:center;color:#8b949e\">No players online</td></tr>\n"
"        </tbody>\n"
"      </table>\n"
"    </div>\n"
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
"    <h2>Create Account &amp; Character</h2>\n"
"    <p style=\"color:#8b949e;font-size:13px;margin-bottom:8px\">Instant registration (no email required). Log in immediately with your Tibia 7.70 / 7.72 client.</p>\n"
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
"        <input type=\"text\" id=\"pl-name\" placeholder=\"Character Name (e.g.Alice)\" required>\n"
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
"function drawRadar(players) {\n"
"  var c = document.getElementById('world-radar');\n"
"  if (!c || !c.getContext) return;\n"
"  var ctx = c.getContext('2d');\n"
"  ctx.clearRect(0, 0, c.width, c.height);\n"
"  ctx.strokeStyle = '#1e293b'; ctx.lineWidth = 1;\n"
"  for (var gx=0; gx<c.width; gx+=60) { ctx.beginPath(); ctx.moveTo(gx,0); ctx.lineTo(gx,c.height); ctx.stroke(); }\n"
"  for (var gy=0; gy<c.height; gy+=60) { ctx.beginPath(); ctx.moveTo(0,gy); ctx.lineTo(c.width,gy); ctx.stroke(); }\n"
"  function mapX(x) { return ((x - 31900) / 1600) * c.width; }\n"
"  function mapY(y) { return ((y - 31500) / 1500) * c.height; }\n"
"  ctx.font = '11px monospace';\n"
"  for (var i=0; i<CITIES.length; i++) {\n"
"    var ct = CITIES[i], cx = mapX(ct.x), cy = mapY(ct.y);\n"
"    ctx.fillStyle = '#475569'; ctx.fillRect(cx-3, cy-3, 6, 6);\n"
"    ctx.fillStyle = '#94a3b8'; ctx.fillText(ct.name, cx+6, cy+3);\n"
"  }\n"
"  if (players) {\n"
"    for (var j=0; j<players.length; j++) {\n"
"      var p = players[j], px = mapX(p.x), py = mapY(p.y);\n"
"      ctx.beginPath(); ctx.arc(px, py, 5, 0, Math.PI*2);\n"
"      ctx.fillStyle = '#4ade80'; ctx.fill();\n"
"      ctx.fillStyle = '#f0c040'; ctx.fillText(p.name + ' (L' + p.level + ')', px+8, py+4);\n"
"    }\n"
"  }\n"
"}\n"
"function fmtUptime(s) {\n"
"  var d=Math.floor(s/86400), h=Math.floor((s%86400)/3600), m=Math.floor((s%3600)/60), sec=s%60;\n"
"  var res=\"\"; if (d>0) res+=d+\"d \"; if (h>0||d>0) res+=h+\"h \"; if (m>0||h>0||d>0) res+=m+\"m \"; res+=sec+\"s\";\n"
"  return res;\n"
"}\n"
"function updateStatus() {\n"
"  fetch('/api/status').then(function(r){return r.json();}).then(function(d){\n"
"    document.getElementById('val-platform').textContent = d.platform || 'TibiaESP';\n"
"    document.getElementById('val-uptime').textContent = fmtUptime(d.uptime_seconds || 0);\n"
"    document.getElementById('val-players').textContent = (d.player_count || 0) + ' / ' + (d.max_players || 8);\n"
"    document.getElementById('val-monsters').textContent = (d.monsters_active || 0) + ' / ' + (d.monsters_total || 200);\n"
"    document.getElementById('val-spawns').textContent = (d.monster_homes_total || 0);\n"
"    document.getElementById('val-houses').textContent = (d.houses_owned || 0) + ' / ' + (d.houses_total || 0);\n"
"    if (d.free_heap > 0) {\n"
"      document.getElementById('val-memory').textContent = Math.round(d.free_heap/1024) + ' KB Free';\n"
"    } else {\n"
"      document.getElementById('val-memory').textContent = 'Static / Bounded';\n"
"    }\n"
"    drawRadar(d.players || []);\n"
"    var tb = document.getElementById('player-table');\n"
"    if (!d.players || d.players.length === 0) {\n"
"      tb.innerHTML = '<tr><td colspan=\"7\" style=\"text-align:center;color:#8b949e\">No players online</td></tr>';\n"
"    } else {\n"
"      var h = '';\n"
"      for (var i=0; i<d.players.length; i++) {\n"
"        var p = d.players[i];\n"
"        var hpPct = Math.round(p.health * 100 / Math.max(1, p.max_health));\n"
"        var manaPct = Math.round(p.mana * 100 / Math.max(1, p.max_mana));\n"
"        h += '<tr>';\n"
"        h += '<td><strong>' + p.name + '</strong></td>';\n"
"        h += '<td>' + p.level + '</td>';\n"
"        h += '<td><span class=\"voc-badge\">' + p.vocation + '</span></td>';\n"
"        h += '<td><div class=\"bar-wrap\"><div class=\"bar-hp\" style=\"width:'+hpPct+'%\"></div></div> ' + p.health + '/' + p.max_health + '</td>';\n"
"        h += '<td><div class=\"bar-wrap\"><div class=\"bar-mana\" style=\"width:'+manaPct+'%\"></div></div> ' + p.mana + '/' + p.max_mana + '</td>';\n"
"        h += '<td>' + (p.bank_balance || 0) + ' gp</td>';\n"
"        h += '<td>(' + p.x + ', ' + p.y + ', ' + p.z + ')</td>';\n"
"        h += '</tr>';\n"
"      }\n"
"      tb.innerHTML = h;\n"
"    }\n"
"  }).catch(function(e){ console.error(e); });\n"
"}\n"
"function triggerRaid(name) {\n"
"  fetch('/api/raid', {\n"
"    method: 'POST',\n"
"    headers: { 'Content-Type': 'application/json', 'Accept': 'application/json' },\n"
"    body: JSON.stringify({ raid: name })\n"
"  }).then(function(r){ return r.json(); }).then(function(d){\n"
"    var t = document.getElementById('raid-toast');\n"
"    t.textContent = d.triggered ? ('Triggered raid: ' + name) : ('Failed to trigger raid: ' + name);\n"
"    t.style.display = 'block';\n"
"    updateStatus();\n"
"    setTimeout(function(){ t.style.display = 'none'; }, 4000);\n"
"  });\n"
"}\n"
"function saveWorld() {\n"
"  fetch('/api/save', { method: 'POST', headers: { 'Accept': 'application/json' } }).then(function(r){ return r.json(); }).then(function(d){\n"
"    var t = document.getElementById('broadcast-toast');\n"
"    t.textContent = 'World, characters, and house items saved!';\n"
"    t.style.display = 'block';\n"
"    setTimeout(function(){ t.style.display = 'none'; }, 4000);\n"
"  });\n"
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
"    var t = document.getElementById('register-toast');\n"
"    t.textContent = d.created ? ('Created character ' + d.character + ' on account ' + d.account + '!') : ('Error: ' + (d.error || 'Registration failed'));\n"
"    t.style.display = 'block';\n"
"    updateStatus();\n"
"    setTimeout(function(){ t.style.display = 'none'; }, 5000);\n"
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
"    var t = document.getElementById('player-toast');\n"
"    t.textContent = d.updated ? ('Updated character ' + payload.name) : ('Character not found: ' + payload.name);\n"
"    t.style.display = 'block';\n"
"    updateStatus();\n"
"    setTimeout(function(){ t.style.display = 'none'; }, 4000);\n"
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
"    var t = document.getElementById('broadcast-toast');\n"
"    t.textContent = 'Broadcast sent: \"' + msg + '\"';\n"
"    t.style.display = 'block';\n"
"    input.value = '';\n"
"    setTimeout(function(){ t.style.display = 'none'; }, 4000);\n"
"  });\n"
"});\n"
"updateStatus();\n"
"setInterval(updateStatus, 3000);\n"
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

static void strbuf_append(StrBuf* sb, const char* str)
{
    if (!sb || !str) return;
    size_t slen = strlen(str);
    if (sb->len + slen < sb->cap) {
        memcpy(sb->buf + sb->len, str, slen);
        sb->len += slen;
        sb->buf[sb->len] = '\0';
    }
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
    free_client->deadline_ms = net_now_ms() + 3000;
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
    static char report[2048];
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
    static char json_body[16384];
#endif

    uint32_t now = net_now_ms();
    uint32_t uptime_sec = (now - srv->start_time_ms) / 1000u;

    int online_count = 0;
    for (int i = 0; i < srv->max_sessions; ++i) {
        GameSession* s = &srv->sessions[i];
        if (s->active && s->logged_in && !s->dead) {
            online_count++;
        }
    }

    int monsters_active = 0;
    uint16_t monster_homes_total = 0;
    if (srv->world) {
        monster_homes_total = srv->world->monster_home_count;
        for (int i = 0; i < MAX_MONSTERS; ++i) {
            if (srv->world->monsters[i].active) {
                monsters_active++;
            }
        }
    }

    int houses_total = houses_count();
    int houses_owned = 0;
    for (int i = 0; i < houses_total; ++i) {
        House* h = house_get_by_index(i);
        if (h && h->owner[0] != '\0') {
            houses_owned++;
        }
    }

    uint32_t free_heap = 0;
    uint32_t free_psram = 0;
    const char* platform_name = "PC";
#if defined(ARDUINO) || defined(ESP32)
    free_heap = (uint32_t)ESP.getFreeHeap();
    free_psram = (uint32_t)ESP.getFreePsram();
    platform_name = "ESP32-S3";
#endif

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
                  free_psram);

    int added = 0;
    for (int i = 0; i < srv->max_sessions; ++i) {
        GameSession* s = &srv->sessions[i];
        if (s->active && s->logged_in && !s->dead) {
            if (added > 0) {
                strbuf_append(&jb, ",");
            }
            strbuf_printf(&jb,
                          "{\"name\":\"%s\","
                          "\"level\":%u,"
                          "\"vocation\":\"%s\","
                          "\"health\":%u,"
                          "\"max_health\":%u,"
                          "\"mana\":%u,"
                          "\"max_mana\":%u,"
                          "\"bank_balance\":%u,"
                          "\"x\":%u,"
                          "\"y\":%u,"
                          "\"z\":%u}",
                          s->name,
                          (unsigned)s->level,
                          get_vocation_name(s->vocation),
                          (unsigned)s->health,
                          (unsigned)s->max_health,
                          (unsigned)s->mana,
                          (unsigned)s->max_mana,
                          (unsigned)s->bank_balance,
                          (unsigned)s->x,
                          (unsigned)s->y,
                          (unsigned)s->z);
            added++;
        }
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
        saved_count = player_store_save_all(srv->world);
    }
    houses_save();
    printf("[HTTP] Saved all players (%d saved) and houses to disk\n", saved_count);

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
        } else if (strcmp(path, "/api/raid") == 0) {
            handle_post_raid(srv, client, body);
        } else if (strcmp(path, "/api/player") == 0) {
            handle_post_player(srv, client, body);
        } else if (strcmp(path, "/api/register") == 0) {
            handle_post_register(srv, client, body);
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
