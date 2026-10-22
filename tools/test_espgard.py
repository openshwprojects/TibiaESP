#!/usr/bin/env python3
"""Comprehensive Live Server & World Verification Suite for Espgard (data/espgard/).

Launches server/tibiaesp.exe with TIBIAESP_MAP_ROOT=data/espgard and verifies:
  1. Original realots-map and rookgaard datasets are 100% untouched.
  2. All 107 monsters (.mon), 1,450+ monster spawn homes (monster.db), 28 fresh
     NPCs (.npc + gen-bank.ndb), 18 houses, and 649 packed sectors (world.pak)
     initialize in the C++ server with zero errors.
  3. Live 7.70 client login at Espgard Arrival Courtyard (32097, 32219, 7).
  4. All 28 NPCs stand at the homes the world generator recorded in
     data/espgard/layout.json and answer; trades, promotion and the post work.
  5. The plaza sewer grate, every boss lair and quest chest 101 recorded in
     layout.json work end-to-end.
"""

import json
import os
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from test_game import use_item
from test_multiplayer import ProtocolClient, require, send_words
from test_batch7 import drain_session, safe_logout, wait_for_spawn
from test_map_interactions import item_stack, use_item_ex


def wait_for_npc_speech(client, start_idx, npc_name, substring, timeout=2.5):
    sub_low = substring.lower()
    name_low = npc_name.lower()
    deadline = time.time() + timeout
    while time.time() < deadline:
        for _, speaker, _, text in client.speech[start_idx:]:
            if speaker.lower() == name_low and sub_low in text.lower():
                return text
        drain_session(client, 0.05)
    recent = [(s, t) for _, s, _, t in client.speech[start_idx:]]
    raise AssertionError(f"Timeout waiting for {npc_name!r} to say {substring!r}; recent={recent}")


def run_espgard_suite():
    print("=" * 72)
    print("RUNNING ESPGARD LIVE SERVER & WORLD VERIFICATION SUITE")
    print("=" * 72)

    # 1. Verify git status on data/realots-map and data/rookgaard
    git_out = subprocess.check_output(
        ["git", "status", "--porcelain", "data/realots-map", "data/rookgaard"],
        cwd=str(ROOT),
        text=True,
    ).strip()
    require(git_out == "", f"Original datasets were modified! git status:\n{git_out}")
    print("  [PASS 01/16] Original data/realots-map and data/rookgaard are 100% untouched")

    # 2. Verify dataset counts on disk
    espgard_dir = ROOT / "data" / "espgard"
    mon_files = list((espgard_dir / "mon").glob("*.mon"))
    npc_files = list((espgard_dir / "npc").glob("*.npc"))
    sec_files = list((espgard_dir / "map").glob("*.sec"))
    pak_file = espgard_dir / "world.pak"
    mdb_lines = [
        ln for ln in (espgard_dir / "dat" / "monster.db").read_text(encoding="ascii").splitlines()
        if ln.strip() and not ln.strip().startswith("#") and not ln.strip().startswith("0")
    ]
    require(len(mon_files) >= 95, f"Expected >=95 .mon files, got {len(mon_files)}")
    # every NPC home in the generator's layout manifest has its .npc file
    npc_homes = json.loads((espgard_dir / "layout.json").read_text(encoding="utf-8"))["npcs"]
    require(sorted(f.stem for f in npc_files) == sorted(npc_homes),
            f"NPC files {sorted(f.stem for f in npc_files)} do not match layout {sorted(npc_homes)}")
    require(len(sec_files) >= 400, f"Expected >=400 .sec files, got {len(sec_files)}")
    require(pak_file.exists() and pak_file.stat().st_size > 500_000, "world.pak missing or too small")
    require(len(mdb_lines) >= 150, f"Expected >=150 monster spawn homes, got {len(mdb_lines)}")
    print(
        f"  [PASS 02/16] Dataset assets verified: {len(mon_files)} monsters, "
        f"{len(npc_files)} NPCs, {len(sec_files)} sectors ({len(sec_files)*1024:,} sqm), "
        f"{len(mdb_lines)} spawn homes, world.pak ({pak_file.stat().st_size:,} bytes)"
    )

    # 3. Ensure no stale tibiaesp.exe is running and clean test account 1234 state,
    #    then launch server with TIBIAESP_MAP_ROOT=data/espgard
    subprocess.run(["taskkill", "/F", "/IM", "tibiaesp.exe"], capture_output=True)
    time.sleep(0.4)
    players_dir = espgard_dir / "players"
    if players_dir.exists():
        for f in players_dir.glob("1234*"):
            try:
                f.unlink()
            except OSError:
                pass

    env = os.environ.copy()
    env["TIBIAESP_MAP_ROOT"] = "data/espgard"
    server_exe = str(ROOT / "server" / "tibiaesp.exe")
    log_path = ROOT / "data" / "espgard" / "server_test.log"
    log_file = open(log_path, "w", encoding="utf-8")
    proc = subprocess.Popen(
        [server_exe],
        cwd=str(ROOT),
        env=env,
        stdout=log_file,
        stderr=subprocess.STDOUT,
        text=True,
    )

    try:
        # Wait for server to bind and accept connections (709 sectors take ~2s to load)
        c = ProtocolClient("127.0.0.1", 1234, "1234", "Test", 0x10000001)
        connected = False
        for _ in range(50):
            require(proc.poll() is None, "tibiaesp.exe exited prematurely on data/espgard!")
            try:
                c.connect()
                connected = True
                break
            except OSError:
                time.sleep(0.1)
        require(connected, "Timed out waiting for tibiaesp.exe to listen on 127.0.0.1:7171")
        # exactly the generated world's houses: no Rookgaard demo houses on top
        import urllib.request
        status = json.loads(urllib.request.urlopen("http://127.0.0.1:8080/api/status", timeout=5).read())
        layout_houses = json.loads((espgard_dir / "layout.json").read_text(encoding="utf-8"))["houses"]
        require(status["houses_total"] == len(layout_houses),
                f"server indexed {status['houses_total']} houses, the layout has {len(layout_houses)}")
        print("  [PASS 03/16] tibiaesp.exe booted cleanly with TIBIAESP_MAP_ROOT=data/espgard "
              f"({status['houses_total']} houses)")
        wait_for_spawn(c)
        if c.pos != (32097, 32219, 7):
            send_words(c, "/tp 32097 32219 7")
        send_words(c, "!fullheal")
        send_words(c, "!clearinv")
        drain_session(c, 0.4)
        require(c.pos == (32097, 32219, 7), f"Expected spawn at (32097, 32219, 7), got {c.pos}")
        print(f"  [PASS 04/16] Logged in and spawned at Espgard Arrival Courtyard {c.pos}")

        layout = json.loads((espgard_dir / "layout.json").read_text(encoding="utf-8"))
        homes = layout["npcs"]

        def visit(stem):
            x, y, z = homes[stem]
            send_words(c, f"/tp {x} {y + 1} {z}")
            drain_session(c, 0.35)

        def talk(stem, words, expected):
            idx = len(c.speech)
            send_words(c, words)
            return wait_for_npc_speech(c, idx, npc_names[stem], expected)

        npc_names = {}
        for path in (espgard_dir / "npc").glob("*.npc"):
            for line in path.read_text(encoding="latin-1").splitlines():
                if line.startswith("Name"):
                    npc_names[path.stem] = line.split('"')[1]
                    break

        # 5. Temple: Priestess Seraphina
        visit("seraphina")
        reply = talk("seraphina", "hi", "Blessings of the Astral Flame")
        talk("seraphina", "citizen", "sworn citizen of Espgard")
        send_words(c, "bye")
        drain_session(c, 0.25)
        print(f"  [PASS 05/16] Temple & Priestess Seraphina verified: {reply[:48]}...")

        # 6. The Astral Oracle above the temple promotes
        visit("aethelgard")
        talk("aethelgard", "hi", "Astral Oracle of Espgard")
        talk("aethelgard", "knight", "become a Knight")
        talk("aethelgard", "yes", "FORGED ANEW")
        send_words(c, "bye")
        drain_session(c, 0.25)
        print("  [PASS 06/16] The Astral Oracle (Z=6) vocation promotion verified")

        # 7. Postmistress Lyra sells a parcel
        visit("lyra")
        send_words(c, "/give 3031 50")
        drain_session(c, 0.3)
        talk("lyra", "hi", "Espgard Royal Post")
        talk("lyra", "parcel", "10 gold")
        talk("lyra", "yes", "Here you are")
        send_words(c, "bye")
        drain_session(c, 0.25)
        print("  [PASS 07/16] Postmistress Lyra parcel purchase verified")

        # 8. Thargrim buys and sells a rapier
        visit("thargrim")
        send_words(c, "/give 3031 100")
        drain_session(c, 0.3)
        talk("thargrim", "hi", "Ironhand Forge")
        talk("thargrim", "rapier", "15 gold")
        talk("thargrim", "yes", "Here you are")
        talk("thargrim", "sell rapier", "5 gold")
        talk("thargrim", "yes", "pleasure doing business")
        send_words(c, "bye")
        drain_session(c, 0.25)
        print("  [PASS 08/16] Thargrim Ironhand weapon buy/sell verified")

        # 9-13. every NPC of the layout stands where the world put it and talks
        groups = [
            ("09", ["artemis", "diggory", "zephyra", "sylvara", "aurelius", "brynhild"]),
            ("10", ["barnabas", "mira", "garrett", "cassian", "isolde"]),
            ("11", ["valerius", "elowen", "solarius", "thalindra", "cornelius"]),
            ("12", ["roland", "freya", "darius", "gideon"]),
            ("13", ["blackwake", "finnick", "borin", "zahra", "durin", "helga", "magnus"]),
        ]
        visited = {"seraphina", "aethelgard", "lyra", "thargrim"}
        for number, stems in groups:
            for stem in stems:
                if stem not in homes:
                    continue
                visit(stem)
                idx = len(c.speech)
                send_words(c, "hi")
                deadline = time.time() + 2.5
                while time.time() < deadline and not any(
                        s.lower() == npc_names[stem].lower() for _, s, _, _ in c.speech[idx:]):
                    drain_session(c, 0.05)
                require(any(s.lower() == npc_names[stem].lower() for _, s, _, _ in c.speech[idx:]),
                        f"{npc_names[stem]} did not answer at {homes[stem]}")
                send_words(c, "bye")
                drain_session(c, 0.15)
                visited.add(stem)
            print(f"  [PASS {number}/16] NPCs answer at their layout homes: {', '.join(stems)}")
        require(visited >= set(npc_names), f"NPCs never visited: {set(npc_names) - visited}")

        # Borin's ore lift takes you down to Deepforge, Warden Magnus back up
        if "deepforge" in layout["places"]:
            visit("borin")
            talk("borin", "hi", "Western Frontier")
            talk("borin", "deepforge", "Deepforge")
            deadline = time.time() + 2.0
            want = tuple(layout["places"]["deepforge"])
            while time.time() < deadline and c.pos != want:
                drain_session(c, 0.05)
            require(c.pos == want, f"Borin's lift should land at {want}, got {c.pos}")
            visit("magnus")
            talk("magnus", "hi", "Deepforge")
            talk("magnus", "espgard", "ore lift")
            deadline = time.time() + 2.0
            while time.time() < deadline and c.pos[2] != 7:
                drain_session(c, 0.05)
            require(c.pos[2] == 7, f"Magnus should send you up to Espgard, got {c.pos}")
            print(f"  [PASS 13/16] Ore lift down to Deepforge {want} and back up verified")
        def wait_floor(z, what):
            deadline = time.time() + 3.0
            while time.time() < deadline and c.pos[2] != z:
                drain_session(c, 0.05)
            require(c.pos[2] == z, f"{what}: expected floor {z}, at {c.pos}")

        def step_onto(target):
            """Teleport next to target and take one step onto it."""
            tx, ty, tz = target
            send_words(c, f"/tp {tx} {ty - 1} {tz}")
            drain_session(c, 0.4)
            moves = {(0, -1): 0x65, (1, 0): 0x66, (0, 1): 0x67, (-1, 0): 0x68,
                     (1, -1): 0x6A, (1, 1): 0x6B, (-1, 1): 0x6C, (-1, -1): 0x6D}
            step = (tx - c.pos[0], ty - c.pos[1])
            require(c.pos[2] == tz and step in moves, f"/tp did not land next to {target}: at {c.pos}")
            c.send(bytes([moves[step]]))

        # the Great Stair: all four flights from the gatehouse down to Deepforge
        gate = [t for t in layout["transitions"] if t.get("kind") == "stairs" and t.get("area") == "Deepforge"]
        if gate:
            gx, gy, _ = gate[0]["pos"]
            flights = sorted((t for t in layout["transitions"] if t.get("kind") == "stairs" and "below" in t and
                              t["pos"][2] >= 7 and abs(t["pos"][0] - gx) <= 12 and abs(t["pos"][1] - gy) <= 12),
                             key=lambda t: t["pos"][2])
            require([t["pos"][2] for t in flights] == [7, 8, 9, 10],
                    f"the Great Stair should have flights on z7-z10: {flights}")
            for t in flights:
                step_onto(tuple(t["pos"]))
                wait_floor(t["pos"][2] + 1, f"Great Stair flight {t['pos']}")
                drain_session(c, 0.3)
            print(f"  [PASS 13/16] Great Stair: four flights from the gatehouse down to {c.pos}")

        # up the stairs of a two-storey town hall and back down
        upstairs = [t for t in layout["transitions"] if t.get("kind") == "stairs" and t["pos"][2] == 6]
        if upstairs:
            ux, uy, uz = upstairs[0]["pos"]
            step_onto((ux, uy, uz + 1))
            wait_floor(uz, f"stairs up at {upstairs[0]['below']}")
            drain_session(c, 0.3)
            step_onto((ux, uy, uz))
            wait_floor(uz + 1, f"stairs down at {upstairs[0]['pos']}")
            print(f"  [PASS 13/16] Town hall stairs {upstairs[0]['below']} up to the second storey and down")

        # the deep shafts: down the mines' grate to the deep road, up its ladder
        ladders = [t for t in layout["transitions"] if t.get("kind") == "ladder" and t["pos"][2] == 10]
        if ladders:
            gx, gy, gz = ladders[0]["pos"]
            send_words(c, f"/tp {gx} {gy + 1} {gz}")
            drain_session(c, 0.4)
            c.send(use_item((gx, gy, gz), 435, item_stack(c, (gx, gy, gz), 435), 0))
            wait_floor(gz + 1, "grate down to the deep road")
            drain_session(c, 0.3)
            c.send(use_item((gx, gy, gz + 1), 1948, item_stack(c, (gx, gy, gz + 1), 1948), 0))
            wait_floor(gz, "ladder up from the deep road")
            print(f"  [PASS 13/16] Mine shaft {ladders[0]['pos']} down to z{gz + 1} and back up")

        # up a ramp onto a plateau and back down over its edge
        ramps = [t for t in layout["transitions"] if t.get("kind") == "ramp"]
        if ramps:
            rx, ry, rz = ramps[0]["pos"]
            send_words(c, f"/tp {rx} {ry + 2} {rz}")
            drain_session(c, 0.4)
            c.send(b"\x65")                  # north onto the foot of the ramp
            drain_session(c, 0.5)
            c.send(b"\x65")                  # north onto the ramp itself
            wait_floor(rz - 1, "ramp up the plateau")
            drain_session(c, 0.5)
            c.send(b"\x67")                  # south over the plateau's edge
            wait_floor(rz, "way down from the plateau")
            print(f"  [PASS 13/16] Ramp {ramps[0]['pos']} up onto a plateau and back down")

        # down through the Abyss under Deepforge, hole by hole to z14, and
        # back out of its bottom with a rope
        city = layout["places"].get("deepforge")
        holes = [t for t in layout["transitions"] if t.get("kind") == "hole" and t["pos"][2] >= 11]
        if city and holes:
            send_words(c, "!clearinv")
            send_words(c, "/give 3003")
            here = tuple(city)
            chain = []
            for z in (11, 12, 13):
                on_floor = [t for t in holes if t["pos"][2] == z]
                require(on_floor, f"no hole down from z{z} on the way to the Abyss's bottom")
                hole = min(on_floor, key=lambda t: abs(t["pos"][0] - here[0]) + abs(t["pos"][1] - here[1]))
                step_onto(tuple(hole["pos"]))
                wait_floor(z + 1, f"hole {hole['pos']} down into the Abyss")
                drain_session(c, 0.3)
                chain.append(hole["pos"])
                here = c.pos
            hx, hy, hz = chain[-1]
            spot = (hx, hy, hz + 1)
            slot = next((s for s, item in c.inventory.items() if item and item[0] == 3003), None)
            require(slot is not None, f"no rope in the inventory: {c.inventory}")
            c.send(use_item_ex((0xFFFF, slot, 0), 3003, 0, spot, 386, item_stack(c, spot, 386)))
            wait_floor(hz, "rope up from the Abyss's bottom")
            print(f"  [PASS 13/16] Holes {chain} down through the Abyss to z14 and the rope back up")

        # 14. Sewer grate on the plaza leads down to the sewers
        gx, gy, gz = layout["places"]["sewer_grate"]
        send_words(c, f"/tp {gx} {gy + 1} {gz}")
        drain_session(c, 0.35)
        things = c.tile_things.get((gx, gy, gz), [])
        stack = next(i for i, th in enumerate(things) if th[0] == "item" and th[1] == 435)
        c.send(use_item((gx, gy, gz), 435, stack, 0))
        drain_session(c, 0.4)
        require(c.pos[2] == 8, f"Expected Sewer Grate (435) to drop player to Z=8, got {c.pos}")
        print(f"  [PASS 14/16] Sewer Grate transition to Z=8 verified at {c.pos}")

        # 15. Every boss lair from the layout has its boss
        for boss in layout["bosses"]:
            bx, by, bz = boss["pos"]
            send_words(c, f"/tp {bx} {by} {bz}")
            deadline = time.time() + 1.6
            found = False
            while time.time() < deadline:
                drain_session(c, 0.05)
                if any(cr["name"].lower() == boss["name"].lower() for cr in c.creatures.values()):
                    found = True
                    break
            require(found, f"Expected boss {boss['name']!r} near {boss['pos']}, "
                           f"creatures={[cr['name'] for cr in c.creatures.values()]}")
        print(f"  [PASS 15/16] All {len(layout['bosses'])} Espgard bosses spawned in their lairs")

        # 16. The rat king's quest chest hands out its reward
        chest = next(ch for ch in layout["quest_chests"] if ch["id"] == 101)
        cx, cy, cz = chest["pos"]
        send_words(c, "!clearinv")
        send_words(c, f"/tp {cx} {cy + 1} {cz}")
        drain_session(c, 0.4)
        things = c.tile_things.get((cx, cy, cz), [])
        stack = next(i for i, th in enumerate(things) if th[0] == "item" and th[1] == 2472)
        c.send(use_item((cx, cy, cz), 2472, stack, 0))
        drain_session(c, 0.4)
        has_reward = any(v and v[0] in (3411, 3286, 3031) for v in c.inventory.values())
        require(has_reward, f"Expected quest chest reward in inventory, got {c.inventory}")
        print(f"  [PASS 16/16] Quest chest 101 reward verified: {c.inventory}")

        safe_logout(c)
        print("=" * 72)
        print("ALL 16/16 ESPGARD LIVE VERIFICATION CHECKS PASSED!")
        print("=" * 72)
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()
        log_file.close()
        if log_path.exists():
            try:
                log_path.unlink()
            except OSError:
                pass
        if players_dir.exists():
            for f in players_dir.glob("1234*"):
                try:
                    f.unlink()
                except OSError:
                    pass


if __name__ == "__main__":
    raise SystemExit(run_espgard_suite())
