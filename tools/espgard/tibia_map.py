"""Shared readers for the CipSoft text map and item catalogue.

Used by the Espgard tools to learn how the original map is put together
(terrain_learn.py) and to check what the generator produced.
"""
import re
from collections import namedtuple
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

ItemType = namedtuple("ItemType", "id name flags attrs")

_TYPE_RE = re.compile(r"^TypeID\s*=\s*(\d+)")
_NAME_RE = re.compile(r'^Name\s*=\s*"([^"]*)"')
_FLAGS_RE = re.compile(r"^Flags\s*=\s*\{([^}]*)\}")
_ATTR_RE = re.compile(r"^Attributes\s*=\s*\{([^}]*)\}")


def load_objects(path=None):
    """objects.srv -> {type_id: ItemType}"""
    path = Path(path or ROOT / "data" / "realots-map" / "dat" / "objects.srv")
    types = {}
    current = None
    name, flags, attrs = "", frozenset(), {}
    for line in path.read_text(encoding="latin-1").splitlines():
        line = line.strip()
        m = _TYPE_RE.match(line)
        if m:
            if current is not None:
                types[current] = ItemType(current, name, flags, attrs)
            current = int(m.group(1))
            name, flags, attrs = "", frozenset(), {}
            continue
        m = _NAME_RE.match(line)
        if m:
            name = m.group(1)
            continue
        m = _FLAGS_RE.match(line)
        if m:
            flags = frozenset(f.strip() for f in m.group(1).split(",") if f.strip())
            continue
        m = _ATTR_RE.match(line)
        if m:
            for part in m.group(1).split(","):
                if "=" in part:
                    k, v = part.split("=", 1)
                    try:
                        attrs[k.strip()] = int(v.strip())
                    except ValueError:
                        pass
    if current is not None:
        types[current] = ItemType(current, name, flags, attrs)
    return types


_TILE_RE = re.compile(r"^(\d+)-(\d+):(.*)$")


def _strip_nested(content):
    # drop container contents "Content={...}" nested inside items
    while True:
        new = re.sub(r"Content=\{[^{}]*\}", "", content)
        if new == content:
            return content
        content = new


def read_sector(path):
    """One .sec file -> {(lx, ly): [item ids]} (ground first, then items)."""
    tiles = {}
    for line in Path(path).read_text(encoding="latin-1").splitlines():
        m = _TILE_RE.match(line)
        if not m:
            continue
        rest = m.group(3)
        i = rest.find("Content={")
        if i < 0:
            continue
        body = rest[i + 9:]
        body = body[:body.rfind("}")]
        body = _strip_nested(body)
        ids = []
        for tok in body.split(","):
            tok = tok.strip()
            if tok:
                head = tok.split()[0]
                if head.isdigit():
                    ids.append(int(head))
        if ids:
            tiles[(int(m.group(1)), int(m.group(2)))] = ids
    return tiles


def read_floor(map_dir, z, sector_filter=None):
    """All sectors of floor z -> {(x, y): [ids]} in world coordinates."""
    tiles = {}
    for path in sorted(Path(map_dir).glob("*-%02d.sec" % z)):
        sx, sy, _ = (int(v) for v in path.stem.split("-"))
        if sector_filter and not sector_filter(sx, sy):
            continue
        for (lx, ly), ids in read_sector(path).items():
            tiles[(sx * 32 + lx, sy * 32 + ly)] = ids
    return tiles
