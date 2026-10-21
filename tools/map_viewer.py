#!/usr/bin/env python3
"""Authentic Tibia 7.70 Sprite Extractor, Map Renderer & Interactive In-Place Map Viewer.

Extracts sprites & item metadata directly from:
  - Tibia 7.7/Tibia.dat
  - Tibia 7.7/Tibia.spr
  - data/rookgaard/dat/objects.srv (for DisguiseTarget & item names)

Provides:
  1. CLI Map Renderer:
       python tools/map_viewer.py render --dataset rookgaard --x 32064 --y 32192 --w 64 --h 64 --z 7 --out out.png
       (Supports --composite to render upper floors Z down to Z_min with 3D roofs/mountains!)
  2. Interactive In-Place Web Map Viewer:
       python tools/map_viewer.py serve --port 8090
"""

import argparse
import io
import json
import re
import struct
from collections import defaultdict
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
DAT_PATH = ROOT / "Tibia 7.7" / "Tibia.dat"
SPR_PATH = ROOT / "Tibia 7.7" / "Tibia.spr"
SRV_PATH = ROOT / "data" / "rookgaard" / "dat" / "objects.srv"

PAYLOAD_LEN = {
    0: 2,   # Ground speed
    8: 2,   # Writable max len
    9: 2,   # WritableOnce max len
    21: 4,  # Light (intensity, color)
    24: 4,  # Displacement (dx, dy)
    25: 2,  # Elevation (height)
    28: 2,  # Minimap color
    29: 2,  # LensHelp
}


class TibiaAssets:
    def __init__(self):
        self.dat_bytes = DAT_PATH.read_bytes()
        self.spr_bytes = SPR_PATH.read_bytes()
        _, self.max_item, self.max_outfit, self.max_eff, self.max_mis = struct.unpack_from(
            "<IHHHH", self.dat_bytes, 0
        )
        _, self.num_spr = struct.unpack_from("<IH", self.spr_bytes, 0)
        self.items = {}
        self.sprite_cache = {}
        self.disguise_map = {}
        self.name_map = {}
        self._load_dat()
        self._load_srv()

    def _load_dat(self):
        pos = 12
        for idx in range(self.max_item - 100 + 1):
            attrs = {}
            while True:
                flag = self.dat_bytes[pos]
                pos += 1
                if flag == 0xFF:
                    break
                plen = PAYLOAD_LEN.get(flag, 0)
                attrs[flag] = self.dat_bytes[pos : pos + plen]
                pos += plen
            w, h = self.dat_bytes[pos], self.dat_bytes[pos + 1]
            pos += 2
            exact = 32
            if w > 1 or h > 1:
                exact = self.dat_bytes[pos]
                pos += 1
            layers, px, py, pz, anim = struct.unpack_from("<BBBBB", self.dat_bytes, pos)
            pos += 5
            nspr = w * h * layers * px * py * pz * anim
            spr_ids = struct.unpack_from(f"<{nspr}H", self.dat_bytes, pos)
            pos += nspr * 2
            self.items[100 + idx] = {
                "attrs": attrs,
                "w": w,
                "h": h,
                "exact": exact,
                "layers": layers,
                "px": px,
                "py": py,
                "pz": pz,
                "anim": anim,
                "spr_ids": spr_ids,
            }

    def _load_srv(self):
        if not SRV_PATH.exists():
            return
        text = SRV_PATH.read_text(encoding="latin1")
        for m in re.finditer(r"TypeID\s*=\s*(\d+).*?\n((?:(?!TypeID).*\n)*)", text):
            tid = int(m.group(1))
            body = m.group(2)
            nm = re.search(r'Name\s*=\s*"([^"]*)"', body)
            if nm:
                self.name_map[tid] = nm.group(1)
            dm = re.search(r"DisguiseTarget\s*=\s*(\d+)", body)
            if dm:
                self.disguise_map[tid] = int(dm.group(1))

    def get_sprite(self, sid: int) -> Image.Image:
        if sid in self.sprite_cache:
            return self.sprite_cache[sid]
        if sid <= 0 or sid > self.num_spr:
            img = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
            self.sprite_cache[sid] = img
            return img
        off = struct.unpack_from("<I", self.spr_bytes, 6 + (sid - 1) * 4)[0]
        if off == 0 or off + 5 > len(self.spr_bytes):
            img = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
            self.sprite_cache[sid] = img
            return img
        size = struct.unpack_from("<H", self.spr_bytes, off + 3)[0]
        end = off + 5 + size
        p = off + 5
        buf = bytearray(32 * 32 * 4)
        pix = 0
        spr = self.spr_bytes
        while p < end and pix < 1024:
            trans = spr[p] | (spr[p + 1] << 8)
            p += 2
            pix += trans
            if p >= end or pix >= 1024:
                break
            colored = spr[p] | (spr[p + 1] << 8)
            p += 2
            for _ in range(colored):
                if p + 3 > len(spr) or pix >= 1024:
                    break
                idx = pix * 4
                buf[idx] = spr[p]
                buf[idx + 1] = spr[p + 1]
                buf[idx + 2] = spr[p + 2]
                buf[idx + 3] = 255
                p += 3
                pix += 1
        img = Image.frombytes("RGBA", (32, 32), bytes(buf))
        self.sprite_cache[sid] = img
        return img


class SectorCache:
    def __init__(self):
        # cache[(dataset, sx, sy, z)] = dict of (lx, ly) -> list of int item IDs
        self.cache = {}

    def get_sector(self, dataset: str, sx: int, sy: int, z: int):
        key = (dataset, sx, sy, z)
        if key in self.cache:
            return self.cache[key]
        map_dir = ROOT / "data" / dataset / "map"
        sec_path = map_dir / f"{sx:04d}-{sy:04d}-{z:02d}.sec"
        tiles = {}
        if sec_path.exists():
            for ln in sec_path.read_text(encoding="latin1").splitlines():
                m = re.match(r"^(\d+)-(\d+):.*Content=\{(.+)\}", ln)
                if not m:
                    continue
                lx, ly = int(m.group(1)), int(m.group(2))
                raw = m.group(3)
                # Remove nested container Content={...}
                while True:
                    new_raw = re.sub(r"Content=\{[^{}]*\}", "", raw)
                    if new_raw == raw:
                        break
                    raw = new_raw
                ids = []
                for tok in raw.split(","):
                    tok = tok.strip()
                    if not tok:
                        continue
                    first = tok.split()[0]
                    if first.isdigit():
                        ids.append(int(first))
                if ids:
                    tiles[(lx, ly)] = ids
        self.cache[key] = tiles
        return tiles

    def clear(self, dataset=None):
        if dataset is None:
            self.cache.clear()
        else:
            for k in list(self.cache.keys()):
                if k[0] == dataset:
                    del self.cache[k]

    def get_tile(self, dataset: str, x: int, y: int, z: int):
        sx, lx = divmod(x, 32)
        sy, ly = divmod(y, 32)
        sec = self.get_sector(dataset, sx, sy, z)
        return sec.get((lx, ly), [])


def draw_item_on_canvas(
    assets: TibiaAssets,
    canvas: Image.Image,
    tid: int,
    x: int,
    y: int,
    z: int,
    px_base: int,
    py_base: int,
    elev_offset: int = 0,
    hook_state: int = 0,
):
    tid = assets.disguise_map.get(tid, tid)
    info = assets.items.get(tid)
    if not info:
        return 0
    attrs = info["attrs"]
    w, h = info["w"], info["h"]
    layers = info["layers"]
    px, py, pz = info["px"], info["py"], info["pz"]
    spr_ids = info["spr_ids"]

    # Determine pattern indices (xp, yp, zp)
    if 5 in attrs or 10 in attrs or 11 in attrs:
        xp, yp, zp = 0, 0, 0
    elif 17 in attrs:
        # Hangable item: xp=1 on horizontal (HookSouth) wall, xp=2 on vertical (HookEast) wall
        xp = min(hook_state, px - 1)
        yp, zp = 0, 0
    else:
        xp = x % px
        yp = y % py
        zp = z % pz

    disp_x, disp_y = 0, 0
    if 24 in attrs:
        disp_x, disp_y = struct.unpack_from("<HH", attrs[24], 0)

    elev_add = 0
    if 25 in attrs:
        elev_add = struct.unpack_from("<H", attrs[25], 0)[0]

    for l in range(layers):
        for ty in range(h):
            for tx in range(w):
                s_idx = ((((0 * pz + zp) * py + yp) * px + xp) * layers + l) * h * w + ty * w + tx
                sid = spr_ids[s_idx]
                if sid == 0:
                    continue
                spr_img = assets.get_sprite(sid)
                dest_x = px_base - tx * 32 - disp_x - elev_offset
                dest_y = py_base - ty * 32 - disp_y - elev_offset
                if -32 < dest_x < canvas.width and -32 < dest_y < canvas.height:
                    canvas.alpha_composite(spr_img, (dest_x, dest_y))

    return elev_add


def render_map_region(
    assets: TibiaAssets,
    sec_cache: SectorCache,
    dataset: str,
    x0: int,
    y0: int,
    width: int,
    height: int,
    z: int,
    composite_up_to_z: int = None,
    grid: bool = False,
) -> Image.Image:
    """Render a (width x height) tile region starting at (x0, y0) on floor z.
     include 1-tile padding on top/left for 64x64 sprites, then crop to exact (width*32, height*32).
    """
    pad = 2
    cw = (width + pad * 2) * 32
    ch = (height + pad * 2) * 32
    canvas = Image.new("RGBA", (cw, ch), (18, 18, 22, 255))

    floors = [z]
    if composite_up_to_z is not None and composite_up_to_z < z:
        floors = list(range(z, composite_up_to_z - 1, -1))

    for idx_f, cur_z in enumerate(floors):
        z_shift = z - cur_z
        # Pass 1: Ground (0) and Clip borders (1)
        for ty in range(-pad, height + pad + z_shift):
            wy = y0 + ty
            py_base = (ty - z_shift + pad) * 32
            for tx in range(-pad, width + pad + z_shift):
                wx = x0 + tx
                px_base = (tx - z_shift + pad) * 32
                tids = sec_cache.get_tile(dataset, wx, wy, cur_z)
                if not tids:
                    continue
                for tid in tids:
                    real_id = assets.disguise_map.get(tid, tid)
                    info = assets.items.get(real_id)
                    if not info:
                        continue
                    attrs = info["attrs"]
                    if 0 in attrs or 1 in attrs:
                        draw_item_on_canvas(assets, canvas, tid, wx, wy, cur_z, px_base, py_base, 0, 0)

        # Pass 2: Bottom (2), Regular, and Top (3) items in row-major (y, x) order
        for ty in range(-pad, height + pad + z_shift):
            wy = y0 + ty
            py_base = (ty - z_shift + pad) * 32
            for tx in range(-pad, width + pad + z_shift):
                wx = x0 + tx
                px_base = (tx - z_shift + pad) * 32
                tids = sec_cache.get_tile(dataset, wx, wy, cur_z)
                if not tids:
                    continue
                elev = 0
                hook = 0
                for tid in tids:
                    real_id = assets.disguise_map.get(tid, tid)
                    info = assets.items.get(real_id)
                    if not info:
                        continue
                    attrs = info["attrs"]
                    if 18 in attrs:
                        hook = 1
                    elif 19 in attrs:
                        hook = 2
                    if 0 in attrs or 1 in attrs:
                        continue
                    if 3 not in attrs:
                        elev += draw_item_on_canvas(
                            assets, canvas, tid, wx, wy, cur_z, px_base, py_base, min(elev, 24), hook
                        )
                # Draw Top (3) items last on this tile
                for tid in tids:
                    real_id = assets.disguise_map.get(tid, tid)
                    info = assets.items.get(real_id)
                    if not info:
                        continue
                    attrs = info["attrs"]
                    if 3 in attrs and 0 not in attrs and 1 not in attrs:
                        draw_item_on_canvas(assets, canvas, tid, wx, wy, cur_z, px_base, py_base, 0, hook)

    cropped = canvas.crop((pad * 32, pad * 32, (pad + width) * 32, (pad + height) * 32))
    if grid:
        draw = ImageDraw.Draw(cropped)
        for gx in range(0, width * 32, 32):
            draw.line([(gx, 0), (gx, height * 32)], fill=(255, 255, 255, 40), width=1)
        for gy in range(0, height * 32, 32):
            draw.line([(0, gy), (width * 32, gy)], fill=(255, 255, 255, 40), width=1)
    return cropped


HTML_VIEWER = """<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>Tibia 7.70 Pixel-Accurate Map Viewer (Rookgaard / RealOTS / Espgard)</title>
<style>
  body { margin: 0; background: #121316; color: #e2e8f0; font-family: system-ui, sans-serif; display: flex; flex-direction: column; height: 100vh; overflow: hidden; }
  header { background: #1e2028; padding: 8px 14px; display: flex; gap: 12px; align-items: center; border-bottom: 1px solid #333846; flex-wrap: wrap; }
  select, input, button { background: #282c37; color: #f8fafc; border: 1px solid #475569; border-radius: 4px; padding: 4px 8px; font-size: 13px; }
  button:hover { background: #3b4254; cursor: pointer; }
  #main { display: flex; flex: 1; overflow: hidden; }
  #viewport { flex: 1; overflow: auto; display: flex; justify-content: center; align-items: center; position: relative; background: #0d0e11; }
  #map-container { position: relative; cursor: crosshair; }
  #map-img { image-rendering: pixelated; display: block; }
  #sidebar { width: 320px; background: #181a20; border-left: 1px solid #333846; padding: 12px; overflow-y: auto; font-size: 13px; }
  .preset-btn { margin: 2px; font-size: 12px; padding: 3px 6px; }
  .tile-box { background: #22252e; padding: 8px; border-radius: 6px; margin-top: 8px; border: 1px solid #383e4e; }
  .tag { display: inline-block; padding: 1px 5px; border-radius: 3px; font-size: 11px; margin-right: 4px; background: #334155; }
</style>
</head>
<body>
<header>
  <strong>Tibia 7.70 Map Viewer</strong>
  <label>Dataset:
    <select id="dataset" onchange="loadView()">
      <option value="espgard">espgard</option>
      <option value="rookgaard">rookgaard</option>
      <option value="realots-map">realots-map</option>
    </select>
  </label>
  <label>X: <input type="number" id="x" value="32097" style="width:70px"></label>
  <label>Y: <input type="number" id="y" value="32206" style="width:70px"></label>
  <label>Z: <input type="number" id="z" value="7" min="0" max="15" style="width:45px" onchange="loadView()"></label>
  <label>Size:
    <select id="size" onchange="loadView()">
      <option value="32">32x32</option>
      <option value="48" selected>48x48</option>
      <option value="64">64x64</option>
      <option value="96">96x96</option>
    </select>
  </label>
  <label><input type="checkbox" id="composite" onchange="loadView()"> Roofs/3D (Z..Z-2)</label>
  <label><input type="checkbox" id="grid" onchange="loadView()"> Grid</label>
  <button onclick="loadView()">Go / Refresh</button>
  <div>
    <button class="preset-btn" onclick="jump('rookgaard',32097,32215,7)">Rook Town Z=7</button>
    <button class="preset-btn" onclick="jump('rookgaard',32097,32190,8)">Rook Sewers Z=8</button>
    <button class="preset-btn" onclick="jump('rookgaard',32095,32145,7)">Rook North Bridge/Hills</button>
    <button class="preset-btn" onclick="jump('realots-map',32369,32241,7)">Thais Temple Z=7</button>
    <button class="preset-btn" onclick="jump('realots-map',32590,31960,8)">Dwarven Mines Z=8</button>
    <button class="preset-btn" onclick="jump('espgard',32097,32206,7)">Espgard City Z=7</button>
    <button class="preset-btn" onclick="jump('espgard',32097,32212,8)">Espgard Sewers Z=8</button>
  </div>
</header>
<div id="main">
  <div id="viewport">
    <div id="map-container">
      <img id="map-img" src="" />
    </div>
  </div>
  <div id="sidebar">
    <div><strong>Controls:</strong> Click map to inspect tile, Double-click to re-center, Arrow keys to pan, +/- to change floor Z.</div>
    <div id="hover-info" class="tile-box">Hover or click any tile...</div>
    <div id="tile-details" class="tile-box"></div>
  </div>
</div>
<script>
let curX0 = 32097 - 24, curY0 = 32206 - 24;
function jump(ds, x, y, z) {
  document.getElementById('dataset').value = ds;
  document.getElementById('x').value = x;
  document.getElementById('y').value = y;
  document.getElementById('z').value = z;
  loadView();
}
function loadView() {
  const ds = document.getElementById('dataset').value;
  const cx = parseInt(document.getElementById('x').value);
  const cy = parseInt(document.getElementById('y').value);
  const z = parseInt(document.getElementById('z').value);
  const sz = parseInt(document.getElementById('size').value);
  const comp = document.getElementById('composite').checked ? 1 : 0;
  const grid = document.getElementById('grid').checked ? 1 : 0;
  curX0 = cx - Math.floor(sz / 2);
  curY0 = cy - Math.floor(sz / 2);
  const img = document.getElementById('map-img');
  img.src = `/render.png?dataset=${ds}&x=${curX0}&y=${curY0}&w=${sz}&h=${sz}&z=${z}&composite=${comp}&grid=${grid}&t=${Date.now()}`;
}
document.getElementById('map-img').addEventListener('mousemove', (e) => {
  const rect = e.target.getBoundingClientRect();
  const tx = Math.floor((e.clientX - rect.left) / 32);
  const ty = Math.floor((e.clientY - rect.top) / 32);
  const wx = curX0 + tx, wy = curY0 + ty;
  const z = document.getElementById('z').value;
  document.getElementById('hover-info').innerHTML = `<b>Tile:</b> (${wx}, ${wy}, ${z}) | Sector: ${Math.floor(wx/32)}-${Math.floor(wy/32)}-0${z}`;
});
document.getElementById('map-img').addEventListener('click', async (e) => {
  const rect = e.target.getBoundingClientRect();
  const tx = Math.floor((e.clientX - rect.left) / 32);
  const ty = Math.floor((e.clientY - rect.top) / 32);
  const wx = curX0 + tx, wy = curY0 + ty;
  const z = document.getElementById('z').value;
  const ds = document.getElementById('dataset').value;
  const res = await fetch(`/tile.json?dataset=${ds}&x=${wx}&y=${wy}&z=${z}`);
  const data = await res.json();
  let html = `<b>Selected (${wx}, ${wy}, ${z})</b><br><br>`;
  if (!data.items.length) html += `<i>Empty tile</i>`;
  for (const it of data.items) {
    html += `<div style="margin-bottom:6px"><span class="tag">ID ${it.id}</span> <b>${it.name || 'unnamed'}</b><br><small>Size: ${it.w}x${it.h}, Pat: ${it.px}x${it.py}, Flags: [${it.flags.join(',')}]</small></div>`;
  }
  document.getElementById('tile-details').innerHTML = html;
});
document.getElementById('map-img').addEventListener('dblclick', (e) => {
  const rect = e.target.getBoundingClientRect();
  const tx = Math.floor((e.clientX - rect.left) / 32);
  const ty = Math.floor((e.clientY - rect.top) / 32);
  document.getElementById('x').value = curX0 + tx;
  document.getElementById('y').value = curY0 + ty;
  loadView();
});
window.addEventListener('keydown', (e) => {
  if (e.target.tagName === 'INPUT') return;
  const step = 12;
  if (e.key === 'ArrowLeft') { document.getElementById('x').value = parseInt(document.getElementById('x').value) - step; loadView(); }
  if (e.key === 'ArrowRight') { document.getElementById('x').value = parseInt(document.getElementById('x').value) + step; loadView(); }
  if (e.key === 'ArrowUp') { document.getElementById('y').value = parseInt(document.getElementById('y').value) - step; loadView(); }
  if (e.key === 'ArrowDown') { document.getElementById('y').value = parseInt(document.getElementById('y').value) + step; loadView(); }
  if (e.key === '+' || e.key === '=') { document.getElementById('z').value = Math.max(0, parseInt(document.getElementById('z').value) - 1); loadView(); }
  if (e.key === '-') { document.getElementById('z').value = Math.min(15, parseInt(document.getElementById('z').value) + 1); loadView(); }
});
loadView();
</script>
</body>
</html>
"""


def run_server(port: int):
    assets = TibiaAssets()
    sec_cache = SectorCache()

    class ViewerHandler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def do_GET(self):
            parsed = urlparse(self.path)
            qs = parse_qs(parsed.query)
            if parsed.path == "/":
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.end_headers()
                self.wfile.write(HTML_VIEWER.encode("utf-8"))
            elif parsed.path == "/render.png":
                ds = qs.get("dataset", ["espgard"])[0]
                x = int(qs.get("x", ["32073"])[0])
                y = int(qs.get("y", ["32182"])[0])
                w = min(128, max(8, int(qs.get("w", ["48"])[0])))
                h = min(128, max(8, int(qs.get("h", ["48"])[0])))
                z = int(qs.get("z", ["7"])[0])
                comp = int(qs.get("composite", ["0"])[0])
                grid = int(qs.get("grid", ["0"])[0]) == 1
                sec_cache.clear("espgard")  # Always reload latest espgard sectors
                comp_z = max(0, z - 2) if comp else None
                img = render_map_region(assets, sec_cache, ds, x, y, w, h, z, comp_z, grid)
                buf = io.BytesIO()
                img.save(buf, format="PNG")
                data = buf.getvalue()
                self.send_response(200)
                self.send_header("Content-Type", "image/png")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
            elif parsed.path == "/tile.json":
                ds = qs.get("dataset", ["espgard"])[0]
                x = int(qs.get("x", ["32097"])[0])
                y = int(qs.get("y", ["32206"])[0])
                z = int(qs.get("z", ["7"])[0])
                tids = sec_cache.get_tile(ds, x, y, z)
                out = []
                for tid in tids:
                    real_id = assets.disguise_map.get(tid, tid)
                    info = assets.items.get(real_id, {})
                    out.append({
                        "id": tid,
                        "name": assets.name_map.get(tid, ""),
                        "w": info.get("w", 1),
                        "h": info.get("h", 1),
                        "px": info.get("px", 1),
                        "py": info.get("py", 1),
                        "flags": sorted(list(info.get("attrs", {}).keys())),
                    })
                payload = json.dumps({"x": x, "y": y, "z": z, "items": out}).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.end_headers()
                self.wfile.write(payload)
            else:
                self.send_response(404)
                self.end_headers()

    srv = HTTPServer(("127.0.0.1", port), ViewerHandler)
    print(f"Tibia 7.70 Map Viewer listening on http://127.0.0.1:{port}")
    srv.serve_forever()


def automap_rgb(color):
    """Tibia's 8-bit automap palette: a 6x6x6 colour cube."""
    if color >= 216:
        return (0, 0, 0)
    return ((color // 36) * 51, (color // 6 % 6) * 51, (color % 6) * 51)


def dataset_extent(dataset, z):
    """Tile bounds covered by the dataset's sector files on floor z."""
    xs, ys = [], []
    for path in (ROOT / "data" / dataset / "map").glob("*-%02d.sec" % z):
        sx, sy, _ = path.stem.split("-")
        xs.append(int(sx))
        ys.append(int(sy))
    if not xs:
        raise SystemExit("no sectors on floor %d in %s" % (z, dataset))
    return min(xs) * 32, min(ys) * 32, (max(xs) + 1) * 32, (max(ys) + 1) * 32


def render_minimap(assets, sec_cache, dataset, x0, y0, x1, y1, z, scale=2):
    """One pixel block per tile, coloured like the client's automap: the
    topmost item that carries a minimap colour (Tibia.dat attribute 28)."""
    img = Image.new("RGB", ((x1 - x0) * scale, (y1 - y0) * scale), (0, 0, 0))
    draw = ImageDraw.Draw(img)
    colour_cache = {}
    for y in range(y0, y1):
        for x in range(x0, x1):
            colour = None
            for tid in sec_cache.get_tile(dataset, x, y, z):
                real = assets.disguise_map.get(tid, tid)
                if real not in colour_cache:
                    attr = assets.items.get(real, {}).get("attrs", {}).get(28)
                    colour_cache[real] = struct.unpack_from("<H", attr, 0)[0] if attr else None
                if colour_cache[real] is not None:
                    colour = colour_cache[real]
            if colour is not None:
                px, py = (x - x0) * scale, (y - y0) * scale
                draw.rectangle([px, py, px + scale - 1, py + scale - 1], fill=automap_rgb(colour))
    return img


def main():
    parser = argparse.ArgumentParser(description="Tibia 7.70 Map Renderer & Viewer")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_render = sub.add_parser("render")
    p_render.add_argument("--dataset", default="espgard")
    p_render.add_argument("--x", type=int, required=True)
    p_render.add_argument("--y", type=int, required=True)
    p_render.add_argument("--w", type=int, default=48)
    p_render.add_argument("--h", type=int, default=48)
    p_render.add_argument("--z", type=int, default=7)
    p_render.add_argument("--composite", type=int, default=None)
    p_render.add_argument("--grid", action="store_true")
    p_render.add_argument("--out", required=True)

    p_mini = sub.add_parser("minimap", help="automap-style overview, 1 tile = N pixels")
    p_mini.add_argument("--dataset", default="espgard")
    p_mini.add_argument("--z", type=int, default=7)
    p_mini.add_argument("--x", type=int, default=None)
    p_mini.add_argument("--y", type=int, default=None)
    p_mini.add_argument("--w", type=int, default=None)
    p_mini.add_argument("--h", type=int, default=None)
    p_mini.add_argument("--scale", type=int, default=2)
    p_mini.add_argument("--out", required=True)

    p_serve = sub.add_parser("serve")
    p_serve.add_argument("--port", type=int, default=8090)

    args = parser.parse_args()
    if args.cmd == "render":
        assets = TibiaAssets()
        sec_cache = SectorCache()
        img = render_map_region(
            assets, sec_cache, args.dataset, args.x, args.y, args.w, args.h, args.z, args.composite, args.grid
        )
        out_path = Path(args.out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        img.save(out_path)
        print(f"Rendered {args.dataset} ({args.x},{args.y},z={args.z} {args.w}x{args.h}) -> {out_path}")
    elif args.cmd == "minimap":
        assets = TibiaAssets()
        sec_cache = SectorCache()
        if args.x is None:
            x0, y0, x1, y1 = dataset_extent(args.dataset, args.z)
        else:
            x0, y0 = args.x, args.y
            x1, y1 = x0 + (args.w or 256), y0 + (args.h or 256)
        img = render_minimap(assets, sec_cache, args.dataset, x0, y0, x1, y1, args.z, args.scale)
        out_path = Path(args.out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        img.save(out_path)
        print(f"Minimap {args.dataset} z={args.z} ({x0},{y0})-({x1},{y1}) -> {out_path}")
    elif args.cmd == "serve":
        run_server(args.port)


if __name__ == "__main__":
    main()
