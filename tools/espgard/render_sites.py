#!/usr/bin/env python3
"""Render every site of a generated world with the real Tibia sprites.

Reads the layout manifest the generator writes (data/<dataset>/layout.json)
and produces, in one directory:

  overview-zNN.png   automap-style minimap of each floor, z7 labelled
  site-<name>.png    sprite render of each landmark, travel place and the town
  area-<name>-zNN.png  every floor of every hunting area, cropped to its tiles

    python tools/espgard/render_sites.py                     # all sites
    python tools/espgard/render_sites.py --only catacombs    # name filter
    python tools/espgard/render_sites.py --out shots --scale 0.5

Use it while designing: render, look, fix the generator, rebuild, repeat.
"""
import argparse
import json
import re
import sys
from pathlib import Path

from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import map_viewer as mv  # noqa: E402

ROOT = mv.ROOT


def slug(name):
    return re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")


def floor_bbox(cache, dataset, cx, cy, z, radius):
    """Bounding box of the tiles that exist on floor z around (cx, cy)."""
    xs, ys = [], []
    for y in range(cy - radius, cy + radius + 1):
        for x in range(cx - radius, cx + radius + 1):
            if cache.get_tile(dataset, x, y, z):
                xs.append(x)
                ys.append(y)
    if not xs:
        return None
    return min(xs), min(ys), max(xs) + 1, max(ys) + 1


def save(img, path, scale):
    if scale != 1:
        img = img.resize((max(1, int(img.width * scale)), max(1, int(img.height * scale))), Image.LANCZOS)
    img.convert("RGB").save(path)
    print("  %s (%dx%d)" % (path.name, img.width, img.height))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--dataset", default="espgard")
    ap.add_argument("--out", default=None, help="output directory (default data/<dataset>/renders)")
    ap.add_argument("--only", default=None, help="render only sites whose name contains this text")
    ap.add_argument("--size", type=int, default=40, help="tiles across for a landmark render")
    ap.add_argument("--scale", type=float, default=1.0, help="resize factor for the saved PNGs")
    ap.add_argument("--no-overview", action="store_true")
    args = ap.parse_args()

    data = ROOT / "data" / args.dataset
    layout = json.loads((data / "layout.json").read_text(encoding="utf-8"))
    out = Path(args.out) if args.out else data / "renders"
    out.mkdir(parents=True, exist_ok=True)
    assets = mv.TibiaAssets()
    cache = mv.SectorCache()
    want = (lambda name: args.only.lower() in name.lower()) if args.only else (lambda name: True)

    if not args.no_overview and not args.only:
        floors = sorted({int(p.stem.split("-")[2]) for p in (data / "map").glob("*.sec")})
        x0, y0, x1, y1 = mv.dataset_extent(args.dataset, 7)
        for z in floors:
            img = mv.render_minimap(assets, cache, args.dataset, x0, y0, x1, y1, z, scale=2)
            if z == 7:
                draw = ImageDraw.Draw(img)
                labels = dict(layout.get("landmarks", {}))
                labels.update({a["name"]: a["center"] + [7] for a in layout["spawn_areas"]})
                for name, (x, y, _z) in labels.items():
                    px, py = (x - x0) * 2, (y - y0) * 2
                    draw.ellipse([px - 3, py - 3, px + 3, py + 3], outline=(255, 255, 255))
                    draw.text((px + 5, py - 6), name, fill=(255, 255, 255))
            save(img, out / ("overview-z%02d.png" % z), 1)

    half = args.size // 2
    sites = dict(layout.get("landmarks", {}))
    for name, pos in layout["places"].items():
        sites.setdefault(name, pos)
    seen = set()
    for name, (x, y, z) in sorted(sites.items()):
        if not want(name) or (x, y, z) in seen:
            continue
        seen.add((x, y, z))
        # outdoors the client also draws the floor above (mountain tops,
        # roofs); a site on a plateau is seen from the ground below it
        floor = 7 if z == 6 else z
        img = mv.render_map_region(assets, cache, args.dataset, x - half, y - half,
                                   args.size, args.size, floor, 6 if floor == 7 else None)
        save(img, out / ("site-%s.png" % slug(name)), args.scale)

    for area in layout["spawn_areas"]:
        if not want(area["name"]):
            continue
        cx, cy = area["center"]
        for z in area["floors"]:
            box = floor_bbox(cache, args.dataset, cx, cy, z, 36)
            if not box:
                print("  %s z%d: no tiles" % (area["name"], z))
                continue
            bx0, by0, bx1, by1 = box
            img = mv.render_map_region(assets, cache, args.dataset, bx0, by0, bx1 - bx0, by1 - by0, z)
            save(img, out / ("area-%s-z%02d.png" % (slug(area["name"]), z)), args.scale)
    print("renders in %s" % out)


if __name__ == "__main__":
    main()
