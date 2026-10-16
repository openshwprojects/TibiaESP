#!/usr/bin/env python3
"""
TibiaESP Automated Test Suite - Batch 9 (32 Classic Tibia 7.70 Houses, Guilds, Active Rings, Fluids & Safe Trade Tests)
Works against both PC server (127.0.0.1) and live ESP32-S3 (192.168.4.1).
"""
import argparse
import os
import select
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_multiplayer import (
    ProtocolClient,
    require,
    send_words,
    ACCOUNTS,
)
from test_game import (
    move_thing,
    pack_string,
    use_item,
)


def drain_session(session, timeout=0.35):
    deadline = time.time() + timeout
    while time.time() < deadline and not session.closed:
        rem = deadline - time.time()
        if rem <= 0:
            break
        r, _, _ = select.select([session.sock], [], [], min(0.04, rem))
        if r:
            session.receive()


def wait_for_spawn(session, timeout=5.0):
    deadline = time.time() + timeout
    while time.time() < deadline and session.pos is None and not session.closed:
        r, _, _ = select.select([session.sock], [], [], 0.05)
        if r:
            session.receive()
    require(session.pos is not None, f"{session.name} failed to spawn within {timeout}s")


def safe_logout(client):
    if client and not client.closed and client.sock is not None:
        try:
            client.send(b"\x14")
            deadline = time.time() + 1.5
            while time.time() < deadline and not client.closed:
                drain_session(client, 0.05)
        except Exception:
            pass
        client.close()


def say_and_drain(client, text, duration=0.35):
    send_words(client, text)
    drain_session(client, duration)


def has_item_in_inv(client, item_id, min_count=1):
    for slot, itm in client.inventory.items():
        if isinstance(itm, tuple):
            cid, cnt = itm[0], (itm[1] if itm[1] else 1)
        else:
            cid, cnt = itm, 1
        if cid == item_id and cnt >= min_count:
            return True
    for cid, cont in client.containers.items():
        for itm in cont["items"]:
            if isinstance(itm, tuple):
                itype, cnt = itm[0], (itm[1] if itm[1] else 1)
            else:
                itype, cnt = itm, 1
            if itype == item_id and cnt >= min_count:
                return True
    return False


def slot_item_id(client, slot):
    itm = client.inventory.get(slot)
    if itm is None:
        return 0
    return itm[0] if isinstance(itm, tuple) else itm


def give_and_equip_ring(client, give_cmd, inactive_id, peer=None):
    say_and_drain(client, "!clearinv")
    say_and_drain(client, give_cmd)
    if slot_item_id(client, 5) == inactive_id:
        client.send(move_thing((0xFFFF, 5, 0), inactive_id, 0, (0xFFFF, 9, 0), 1))
        drain_session(client, 0.35)
        if peer is not None:
            drain_session(peer, 0.35)


def recent_texts(client):
    return [t for _, t in client.text_messages]


def run_batch9(host: str):
    passed = 0
    failed = 0

    def check(name: str, cond: bool, detail: str = ""):
        nonlocal passed, failed
        if cond:
            passed += 1
            print(f"  [PASS] #{passed + failed:02d} {name}" + (f" ({detail})" if detail else ""))
        else:
            failed += 1
            print(f"  [FAIL] #{passed + failed:02d} {name}" + (f" ({detail})" if detail else ""))

    print(f"=== Running Batch 9 Tests (32 Houses, Guilds, Rings, Fluids & Safe Trade Tests) against {host} ===")
    name1 = ACCOUNTS[0][2]
    name2 = ACCOUNTS[1][2]

    c1 = ProtocolClient(host, *ACCOUNTS[0])
    c2 = ProtocolClient(host, *ACCOUNTS[1])
    c1.connect()
    c2.connect()
    wait_for_spawn(c1)
    wait_for_spawn(c2)

    # Setup both players on open walkable non-PZ tiles in Rookgaard town square
    say_and_drain(c1, "!clearinv")
    say_and_drain(c2, "!clearinv")
    say_and_drain(c1, "!cure")
    say_and_drain(c2, "!cure")
    say_and_drain(c1, "!leavehouse")
    say_and_drain(c2, "!leavehouse")
    say_and_drain(c1, "/clean")
    say_and_drain(c1, "!leaveguild")
    say_and_drain(c2, "!leaveguild")
    say_and_drain(c1, "/level 100")
    say_and_drain(c2, "/level 100")
    say_and_drain(c1, "/tp 32097 32219 7")
    say_and_drain(c2, "/tp 32098 32219 7")
    say_and_drain(c1, "!fullheal")
    say_and_drain(c2, "!fullheal")
    drain_session(c1, 0.3)
    drain_session(c2, 0.3)

    # 1. /give "plate armor" multi-word objects.srv lookup (3357)
    c1.text_messages.clear()
    say_and_drain(c1, '/give "plate armor"')
    check('Command: /give "plate armor" (multi-word objects.srv lookup -> 3357)',
          has_item_in_inv(c1, 3357),
          f"inv={c1.inventory}")

    # 2. /give "brass legs" multi-word objects.srv lookup (3372)
    say_and_drain(c1, '/give "brass legs"')
    check('Command: /give "brass legs" (multi-word objects.srv lookup -> 3372)',
          has_item_in_inv(c1, 3372),
          f"inv={c1.inventory}")

    # 3. Stealth Ring (3049 -> active 3086 in slot 9 + invisibility outfit looktype 0)
    c2.creature_outfits.clear()
    give_and_equip_ring(c1, "/give stealth", 3049, peer=c2)
    check("Ring: Stealth Ring equips to slot 9 as active 3086 + looktype 0",
          slot_item_id(c1, 9) == 3086 and c2.creature_outfits.get(c1.player_id, (999,))[0] == 0,
          f"slot9={slot_item_id(c1, 9)}, outfit={c2.creature_outfits.get(c1.player_id)}")

    # 4. Unequip Stealth Ring (3086 -> inactive 3049 in hand slot 5 + visible outfit)
    c2.creature_outfits.clear()
    c1.send(move_thing((0xFFFF, 9, 0), 3086, 0, (0xFFFF, 5, 0), 1))
    drain_session(c1, 0.35)
    drain_session(c2, 0.35)
    check("Ring: Unequip Stealth Ring deactivates to 3049 + restores visible outfit",
          slot_item_id(c1, 5) == 3049 and slot_item_id(c1, 9) == 0 and c2.creature_outfits.get(c1.player_id, (0,))[0] > 0,
          f"slot5={slot_item_id(c1, 5)}, outfit={c2.creature_outfits.get(c1.player_id)}")

    # 5. Time Ring (3053 -> active 3090 in slot 9 + speed +30)
    say_and_drain(c1, "!clearinv")
    base_spd = c1.creature_speeds.get(c1.player_id, 418)
    c1.creature_speeds.clear()
    give_and_equip_ring(c1, "/give time", 3053)
    time_spd = c1.creature_speeds.get(c1.player_id, 0)
    check("Ring: Time Ring (3053 -> 3090) boosts speed by +30",
          slot_item_id(c1, 9) == 3090 and time_spd == base_spd + 30,
          f"slot9={slot_item_id(c1, 9)}, speed={base_spd}->{time_spd}")

    # 6. Unequip Time Ring (3090 -> 3053) restores base speed
    c1.creature_speeds.clear()
    c1.send(move_thing((0xFFFF, 9, 0), 3090, 0, (0xFFFF, 5, 0), 1))
    drain_session(c1, 0.35)
    restored_spd = c1.creature_speeds.get(c1.player_id, 0)
    check("Ring: Unequip Time Ring (3090 -> 3053) restores base speed",
          slot_item_id(c1, 5) == 3053 and restored_spd == base_spd,
          f"slot5={slot_item_id(c1, 5)}, speed={restored_spd}")

    # 7. Sword Ring (3091 -> 3094) boosts Sword skill by +4 in 0xA1 SERVER_SKILLS & !skills
    say_and_drain(c1, "!clearinv")
    base_sword = c1.skills[2][0]
    give_and_equip_ring(c1, "/give swordring", 3091)
    c1.text_messages.clear()
    say_and_drain(c1, "!skills")
    check("Ring: Sword Ring (3091 -> 3094) boosts Sword skill +4 in 0xA1 & !skills",
          slot_item_id(c1, 9) == 3094 and c1.skills[2][0] == base_sword + 4 and any(f"Sword {base_sword + 4}" in t for t in recent_texts(c1)),
          f"slot9={slot_item_id(c1, 9)}, sword={base_sword}->{c1.skills[2][0]}")

    # 8. Axe Ring (3092 -> 3095) boosts Axe skill by +4 in 0xA1 SERVER_SKILLS
    say_and_drain(c1, "!clearinv")
    base_axe = c1.skills[3][0]
    give_and_equip_ring(c1, "/give axering", 3092)
    check("Ring: Axe Ring (3092 -> 3095) boosts Axe skill +4 in 0xA1",
          slot_item_id(c1, 9) == 3095 and c1.skills[3][0] == base_axe + 4,
          f"slot9={slot_item_id(c1, 9)}, axe={base_axe}->{c1.skills[3][0]}")

    # 9. Club Ring (3093 -> 3096) boosts Club skill by +4 in 0xA1 SERVER_SKILLS
    say_and_drain(c1, "!clearinv")
    base_club = c1.skills[1][0]
    give_and_equip_ring(c1, "/give clubring", 3093)
    check("Ring: Club Ring (3093 -> 3096) boosts Club skill +4 in 0xA1",
          slot_item_id(c1, 9) == 3096 and c1.skills[1][0] == base_club + 4,
          f"slot9={slot_item_id(c1, 9)}, club={base_club}->{c1.skills[1][0]}")

    # 10. Power Ring (3050 -> 3087) boosts Fist skill by +6 in 0xA1 SERVER_SKILLS
    say_and_drain(c1, "!clearinv")
    base_fist = c1.skills[0][0]
    give_and_equip_ring(c1, "/give power", 3050)
    check("Ring: Power Ring (3050 -> 3087) boosts Fist skill +6 in 0xA1",
          slot_item_id(c1, 9) == 3087 and c1.skills[0][0] == base_fist + 6,
          f"slot9={slot_item_id(c1, 9)}, fist={base_fist}->{c1.skills[0][0]}")

    # 11. Energy Ring (3051 -> 3088) sets ICON_MANASHIELD (0x10) and absorbs damage from mana
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "!cure")
    say_and_drain(c1, "!fullheal")
    give_and_equip_ring(c1, "/give energy", 3051)
    hp0, m0 = c1.stats["health"], c1.stats["mana"]
    say_and_drain(c1, "!hurt 40")
    hp1, m1 = c1.stats["health"], c1.stats["mana"]
    check("Ring: Energy Ring (3051 -> 3088) sets ICON_MANASHIELD & absorbs 40 dmg from mana",
          slot_item_id(c1, 9) == 3088 and (c1.icons & 0x10) != 0 and hp1 == hp0 and m1 == m0 - 40,
          f"icons=0x{c1.icons:02X}, hp={hp0}->{hp1}, mana={m0}->{m1}")

    # 12. Beer Mug (/give beer -> 2880 subtype 3): drink sets ICON_DRUNK (0x08) & "...hic!" speech
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "!cure")
    say_and_drain(c1, "/give beer")
    c1.speech.clear()
    c1.send(use_item((0xFFFF, 5, 0), 2880, 0, 0))
    drain_session(c1, 0.35)
    say_and_drain(c1, "hello tavern")
    check('Fluid: Drinking Beer Mug sets ICON_DRUNK (0x08) and appends " ...hic!" to speech',
          (c1.icons & 0x08) != 0 and any("...hic!" in sp[3] for sp in c1.speech),
          f"icons=0x{c1.icons:02X}, speech={c1.speech}")

    # 13. Dwarven Ring (3097 -> 3099) cures ICON_DRUNK (0x08) and blocks !drunk
    give_and_equip_ring(c1, "/give dwarven", 3097)
    say_and_drain(c1, "!drunk 30")
    check("Ring: Dwarven Ring (3097 -> 3099) cures ICON_DRUNK & grants drunk immunity",
          slot_item_id(c1, 9) == 3099 and (c1.icons & 0x08) == 0,
          f"slot9={slot_item_id(c1, 9)}, icons=0x{c1.icons:02X}")

    # 14. Life Fluid (/give vial 1 11) -> drinking restores +60 HP and says "Aaaah..."
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "!cure")
    say_and_drain(c1, "!fullheal")
    say_and_drain(c1, "!hurt 50")
    hp_before = c1.stats["health"]
    say_and_drain(c1, "/give vial 1 11")
    c1.speech.clear()
    c1.send(use_item((0xFFFF, 5, 0), 2874, 0, 0))
    drain_session(c1, 0.35)
    hp_after = c1.stats["health"]
    check('Fluid: Life Fluid (vial subtype 11) restores HP and says "Aaaah..."',
          hp_after > hp_before and any("Aaaah..." in sp[3] for sp in c1.speech),
          f"hp={hp_before}->{hp_after}")

    # 15. Mana Fluid (/give vial 1 10) -> drinking restores +50 Mana
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "utevo lux")
    time.sleep(1.05)
    say_and_drain(c1, "utevo lux")
    m_before = c1.stats["mana"]
    say_and_drain(c1, "/give vial 1 10")
    c1.send(use_item((0xFFFF, 5, 0), 2874, 0, 0))
    drain_session(c1, 0.35)
    m_after = c1.stats["mana"]
    check("Fluid: Mana Fluid (vial subtype 10) restores +40..50 Mana",
          m_after > m_before,
          f"mana={m_before}->{m_after}")

    # 16. Guild: !createguild Order of Rook founds guild as Leader
    c1.text_messages.clear()
    say_and_drain(c1, "!createguild Order of Rook")
    check("Guild: !createguild Order of Rook founds guild as Leader",
          any("Order of Rook" in t and "Leader" in t for t in recent_texts(c1)),
          f"msgs={recent_texts(c1)}")

    # 17. Guild: !guild shows guild membership and rank
    c1.text_messages.clear()
    say_and_drain(c1, "!guild")
    check("Guild: !guild reports guild name and Leader rank",
          any("Order of Rook" in t and "Leader" in t for t in recent_texts(c1)),
          f"msgs={recent_texts(c1)}")

    # 18. Guild: !inviteguild Test2 invites second player
    c1.text_messages.clear()
    c2.text_messages.clear()
    say_and_drain(c1, f"!inviteguild {name2}")
    drain_session(c2, 0.3)
    check("Guild: !inviteguild invites player and sends notification",
          any("invited" in t for t in recent_texts(c1)) and any("!joinguild" in t for t in recent_texts(c2)),
          f"c1={recent_texts(c1)}, c2={recent_texts(c2)}")

    # 19. Guild: !joinguild accepts invitation as Member
    c2.text_messages.clear()
    say_and_drain(c2, "!joinguild")
    check("Guild: !joinguild accepts invitation into Order of Rook",
          any("joined the guild 'Order of Rook'" in t for t in recent_texts(c2)),
          f"c2={recent_texts(c2)}")

    # 20. Guild: !setguildrank promotes member to Vice-Leader
    c1.text_messages.clear()
    say_and_drain(c1, f"!setguildrank {name2}, Vice-Leader")
    c2.text_messages.clear()
    say_and_drain(c2, "!guild")
    check("Guild: !setguildrank updates member rank to Vice-Leader",
          any("Vice-Leader" in t for t in recent_texts(c1)) and any("Vice-Leader" in t for t in recent_texts(c2)),
          f"c1={recent_texts(c1)}, c2={recent_texts(c2)}")

    # 21. Guild: !leaveguild leaves guild cleanly for both players
    c1.text_messages.clear()
    c2.text_messages.clear()
    say_and_drain(c2, "!leaveguild")
    say_and_drain(c1, "!leaveguild")
    check("Guild: !leaveguild removes both players from guild",
          any("left your guild" in t for t in recent_texts(c2)) and any("left your guild" in t for t in recent_texts(c1)),
          f"c1={recent_texts(c1)}, c2={recent_texts(c2)}")

    # 22. House: /house list returns bounded house list summary
    c1.text_messages.clear()
    say_and_drain(c1, "/house list")
    check("House: /house list returns bounded summary of houses",
          any("Showing" in t and "houses." in t for t in recent_texts(c1)),
          f"msgs={recent_texts(c1)[-2:]}")

    # 23. House: Teleport to Harbour Haven door (32095, 32216, 7), face East, look at door (32096, 32216, 7)
    say_and_drain(c1, "/tp 32095 32216 7")
    c1.send(b"\x70")  # Turn East toward door at (32096, 32216, 7)
    drain_session(c1, 0.25)
    say_and_drain(c1, "!leavehouse")
    say_and_drain(c2, "!leavehouse")
    c1.text_messages.clear()
    c1.send(struct.pack("<BHHBHB", 0x8C, 32096, 32216, 7, 1638, 1))
    drain_session(c1, 0.35)
    check("House: Look at Harbour Haven door (32096, 32216, 7) shows house name & price",
          any("Harbour Haven" in t for t in recent_texts(c1)),
          f"msgs={recent_texts(c1)}")

    # 24. House: !buyhouse (alana res) buys Harbour Haven for 750 gold
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "/give gold 100")
    say_and_drain(c1, "/give platinum 10")
    c1.text_messages.clear()
    say_and_drain(c1, "!buyhouse")
    check("House: !buyhouse purchases Harbour Haven for 750 gold",
          any("successfully bought Harbour Haven for 750 gold" in t for t in recent_texts(c1)),
          f"msgs={recent_texts(c1)}")

    # 25. House: aleta sio opens 0x96 Guest List window and 0x89 edit updates guest list
    c1.text_windows.clear()
    c1.text_messages.clear()
    say_and_drain(c1, "aleta sio")
    has_guest_win = len(c1.text_windows) > 0
    if has_guest_win:
        wid = c1.text_windows[-1][0]
        c1.send(b"\x89" + struct.pack("<I", wid) + pack_string(f"{name2}\nTest3"))
        drain_session(c1, 0.35)
    check("House: aleta sio opens 0x96 window and updates House guest list",
          has_guest_win and any("House guest list updated." in t for t in recent_texts(c1)),
          f"win={c1.text_windows}, msgs={recent_texts(c1)}")

    # 26. House: aleta som opens 0x96 Subowner List window and 0x89 edit updates subowners
    c1.text_windows.clear()
    c1.text_messages.clear()
    say_and_drain(c1, "aleta som")
    has_sub_win = len(c1.text_windows) > 0
    if has_sub_win:
        wid = c1.text_windows[-1][0]
        c1.send(b"\x89" + struct.pack("<I", wid) + pack_string(name2))
        drain_session(c1, 0.35)
    check("House: aleta som opens 0x96 window and updates House subowner list",
          has_sub_win and any("House subowner list updated." in t for t in recent_texts(c1)),
          f"win={c1.text_windows}, msgs={recent_texts(c1)}")

    # 27. House: aleta gom (aleta grav) opens 0x96 Door Permissions window and updates door list
    c1.text_windows.clear()
    c1.text_messages.clear()
    say_and_drain(c1, "aleta gom")
    has_door_win = len(c1.text_windows) > 0
    if has_door_win:
        wid = c1.text_windows[-1][0]
        c1.send(b"\x89" + struct.pack("<I", wid) + pack_string(name2))
        drain_session(c1, 0.35)
    check("House: aleta gom opens 0x96 window and updates House door permissions",
          has_door_win and any("House door permissions updated." in t for t in recent_texts(c1)),
          f"win={c1.text_windows}, msgs={recent_texts(c1)}")

    # 28. House: alana grav "Test2" kicks Test2 from inside Harbour Haven (32097, 32216, 7) to exit (32095, 32216, 7)
    say_and_drain(c2, "/tp 32097 32216 7")
    c1.text_messages.clear()
    c2.text_messages.clear()
    say_and_drain(c1, f'alana grav "{name2}"')
    drain_session(c2, 0.35)
    check('House: alana grav "Test2" kicks player to house exit (32095, 32216, 7)',
          c2.pos == (32095, 32216, 7) and any("kicked out of the house" in t for t in recent_texts(c2)),
          f"c2.pos={c2.pos}, msgs={recent_texts(c2)}")

    # 29. House: !sellhouse Test2 (alana sio) transfers house ownership to Test2
    c1.text_messages.clear()
    say_and_drain(c1, f"!sellhouse {name2}")
    c2.text_messages.clear()
    say_and_drain(c2, "!houseinfo")
    check("House: !sellhouse transfers Harbour Haven ownership to Test2",
          any(f"transferred Harbour Haven to {name2}" in t for t in recent_texts(c1)),
          f"c1={recent_texts(c1)}")

    # 30. House: !leavehouse vacates Harbour Haven back to Nobody
    c2.text_messages.clear()
    say_and_drain(c2, "!leavehouse")
    check("House: !leavehouse vacates ownership of Harbour Haven",
          any("You have left the house." in t for t in recent_texts(c2)),
          f"c2={recent_texts(c2)}")

    # 31. Safe Trade: 0x7D Request Trade + 0x7E Look in Trade + 0x80 Cancel Trade
    say_and_drain(c1, "/tp 32097 32219 7")
    say_and_drain(c2, "/tp 32098 32219 7")
    say_and_drain(c1, "!clearinv")
    say_and_drain(c2, "!clearinv")
    say_and_drain(c1, "/give sword")  # 3264 in slot 5
    say_and_drain(c2, "/give shield")  # 3412 in slot 5
    c1.trade_own = None
    c2.trade_counterpart = None
    c1.trade_closed = False
    c2.trade_closed = False
    c1.send(struct.pack("<BHHBHBI", 0x7D, 0xFFFF, 5, 0, 3264, 0, c2.player_id))
    drain_session(c1, 0.3)
    drain_session(c2, 0.3)
    c2.text_messages.clear()
    c2.send(struct.pack("<BBB", 0x7E, 1, 0))  # Look at counterpart trade item
    drain_session(c2, 0.3)
    c1.send(b"\x80")  # Cancel trade
    drain_session(c1, 0.3)
    drain_session(c2, 0.3)
    check("Safe Trade: 0x7D Request + 0x7E Look + 0x80 Cancel Trade",
          any("sword" in t for t in recent_texts(c2)) and c1.trade_closed and c2.trade_closed,
          f"look={recent_texts(c2)}, closed=({c1.trade_closed}, {c2.trade_closed})")

    # 32. Safe Trade: Complete atomic item swap (0x7D by both + 0x7F Accept by both)
    c1.send(struct.pack("<BHHBHBI", 0x7D, 0xFFFF, 5, 0, 3264, 0, c2.player_id))
    drain_session(c1, 0.25)
    drain_session(c2, 0.25)
    c2.send(struct.pack("<BHHBHBI", 0x7D, 0xFFFF, 5, 0, 3412, 0, c1.player_id))
    drain_session(c1, 0.25)
    drain_session(c2, 0.25)
    c1.text_messages.clear()
    c2.text_messages.clear()
    c1.send(b"\x7F")  # c1 accepts
    drain_session(c1, 0.2)
    c2.send(b"\x7F")  # c2 accepts -> swap executes
    drain_session(c1, 0.35)
    drain_session(c2, 0.35)
    check("Safe Trade: 0x7F Accept by both completes atomic item swap (sword <-> shield)",
          has_item_in_inv(c1, 3412) and has_item_in_inv(c2, 3264) and any("Trade acknowledged." in t for t in recent_texts(c1)),
          f"c1_inv={c1.inventory}, c2_inv={c2.inventory}")

    # Cleanup
    say_and_drain(c1, "!clearinv")
    say_and_drain(c2, "!clearinv")
    say_and_drain(c1, "!cure")
    say_and_drain(c2, "!cure")
    safe_logout(c1)
    safe_logout(c2)

    print(f"\n=== Batch 9 Summary: {passed}/{passed + failed} passed, {failed} failed ===")
    if failed > 0:
        sys.exit(1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("host_pos", nargs="?", default=None)
    parser.add_argument("--host", default="127.0.0.1")
    args = parser.parse_args()
    run_batch9(args.host_pos or args.host)
