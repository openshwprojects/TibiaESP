#!/usr/bin/env python3
"""Batch 10 Automated Test Suite (32 Tests) for TibiaESP (PC & ESP32-S3).

Covers 32 additional classic Tibia 7.70 mechanics:
- Coin Stack Exchange (0x82 Use):
  1. 100 Gold Coins (3031) -> 1 Platinum Coin (3035)
  2. 1 Platinum Coin (3035) -> 100 Gold Coins (3031)
  3. 100 Platinum Coins (3035) -> 1 Crystal Coin (3043)
  4. 1 Crystal Coin (3043) -> 100 Platinum Coins (3035)
- Helmet of the Ancients (HotA):
  5. 7-piece assembly (3222..3228 -> 3229) via 0x82 Use
  6. Ruby infusion (3229 + 3030 -> 3230 Full HotA) via 0x83 Use With
- Books, Scrolls, Instruments & Light Items:
  7. Spellbook (3059) 0x82 Use -> 0x96 Text Window listing learned spells
  8. Writable Scroll (2815) 0x82 Use -> 0x96 Text Window -> 0x89 Edit Text -> Re-read persisted text
  9. Lyre (2949) 0x82 Use -> Green sound notes magic effect (18)
 10. War Horn (2958) 0x82 Use -> Purple sound notes magic effect (22)
 11. Torch (2920 <-> 2921) 0x82 Use light toggle & 0x8D creature light update
- Classic 7.70 Crafting, Fishing & Traps:
 12. Wheat (3605) on Millstone (1943) -> Flour (3603)
 13. Flour (3603) on Mug of Water (2880 subtype 1) -> Lump of Dough (3604)
 14. Lump of Dough (3604) on Oven (2535) -> Bread (3600)
 15. Fishing Rod (3483) without worms ("You need worms to fish.") & with worms (3492) catching Fish (3578)
 16. Bear Trap (3481 -> 3482) arm on ground & step damage when walked on
- Outfit Dialog & Gender Pronouns:
 17. Request Outfit Dialog (0xD2 -> 0xC8 SERVER_OPEN_OUTFIT_DIALOG)
 18. Set Outfit (0xD3 -> 0x8F SERVER_CREATURE_OUTFIT broadcast)
 19. Female Outfit (138) Look-At pronoun ("She is") vs Male ("He is")
- Party & Shared Experience Lifecycle (0xA3..0xA8):
 20. Party Invite (0xA3) & Revoke (0xA5) shield transitions
 21. Party Join (0xA4) & Shared Experience toggle (0xA8)
 22. Party Pass Leadership (0xA6) & Leave/Disband (0xA7)
- VIP List & Combat / PvP / Follow:
 23. VIP Add (0xDC -> 0xD2), Nonexistent buddy error, and VIP Remove (0xDD)
 24. Secure Mode (0xA0 secure=1) blocks unmarked PvP attack (0xA1)
 25. Unprovoked PvP attack (0xA0 secure=0) grants White Skull (3) & Yellow Skull (1) retaliation
 26. Auto-Chase Follow (0xA2 CLIENT_FOLLOW) walks toward target player
- Channels, Private Messages, NPCs, Blessings & Postal System:
 27. Game-Chat Channel Join (0x98 id 4 -> 0xAC) & Channel Broadcast (0x96 type 0x05)
 28. Private Message between players (0x96 type 0x04)
 29. NPC Cipfried greeting ("hi") & Temple Healing ("heal")
 30. NPC Al Dee Buy & Sell Rapier ("hi", "rapier", "yes", "sell rapier", "yes", "bye")
 31. Sacred Blessings (/bless all, /bless check, /bless remove)
 32. Unstamped Parcel (3503) & Label (3507) labeling (/label) and stamping (/stamp -> 3504)
"""
import os
import select
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import move_thing, pack_string, use_item
from test_multiplayer import ProtocolClient, attack_creature, fight_modes, require, send_words
from test_batch7 import drain_session, safe_logout, wait_for_spawn


def pump_sessions(sessions, timeout=0.3):
    deadline = time.time() + timeout
    while time.time() < deadline:
        socks = [s.sock for s in sessions if not s.closed and s.sock is not None]
        if not socks:
            break
        r, _, _ = select.select(socks, [], [], max(0.01, deadline - time.time()))
        for s in sessions:
            if s.sock in r:
                s.receive()


def use_with_pkt(from_pos, from_sprite, from_stack, to_pos, to_sprite, to_stack):
    return struct.pack(
        "<BHHBHBHHBHB",
        0x83,
        from_pos[0],
        from_pos[1],
        from_pos[2],
        from_sprite,
        from_stack,
        to_pos[0],
        to_pos[1],
        to_pos[2],
        to_sprite,
        to_stack,
    )


def look_at_pkt(pos, sprite_id, stackpos):
    return struct.pack("<BHHBHB", 0x8C, pos[0], pos[1], pos[2], sprite_id, stackpos)


def find_msg(client, start_idx, substring):
    sub_low = substring.lower()
    for _, msg in client.text_messages[start_idx:]:
        if sub_low in msg.lower():
            return msg
    return None


def wait_for_msg(client, start_idx, substring, timeout=2.5):
    deadline = time.time() + timeout
    while time.time() < deadline:
        m = find_msg(client, start_idx, substring)
        if m is not None:
            return m
        drain_session(client, 0.05)
    raise AssertionError(
        f"Timeout waiting for {substring!r} in {[m for _, m in client.text_messages[start_idx:]]}"
    )


def run_batch10(host):
    print("=================================================================")
    print(f"  RUNNING BATCH 10 TEST SUITE (32 TESTS) AGAINST {host}")
    print("=================================================================")
    passed = 0
    total = 32

    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s2 = ProtocolClient(host, 1235, "1235", "Test2", 0x10000002)

    try:
        s1.connect()
        wait_for_spawn(s1)
        s2.connect()
        wait_for_spawn(s2)

        # Reset both players at Rookgaard Temple
        for c in (s1, s2):
            send_words(c, "/vocation 1")
            send_words(c, "/level 100")
            send_words(c, "!fullheal")
            send_words(c, "!clearinv")
            send_words(c, "/pk clear")
        send_words(s1, "/tp 32097 32219 7")
        send_words(s2, "/tp 32098 32219 7")
        send_words(s1, "/clean")
        pump_sessions([s1, s2], 0.4)

        def find_inv_slot(c, item_id):
            for sl, val in c.inventory.items():
                if val and val[0] == item_id:
                    return sl
            return None

        # ------------------------------------------------------------------
        # 1. Coin Exchange: 100 Gold (3031) -> 1 Platinum (3035)
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        drain_session(s1, 0.2)
        send_words(s1, "/give 3031 100")
        drain_session(s1, 0.25)
        c_slot = find_inv_slot(s1, 3031)
        require(c_slot is not None and s1.inventory.get(c_slot) == (3031, 100), f"Expected 100 gold in inventory, got {s1.inventory}")
        s1.send(use_item((0xFFFF, c_slot, 0), 3031, 0, 0))
        drain_session(s1, 0.3)
        require(s1.inventory.get(c_slot) == (3035, 1), f"Expected 1 platinum (3035, 1) in slot {c_slot}, got {s1.inventory.get(c_slot)}")
        passed += 1
        print(f"  [PASS 01/{total}] Coin Exchange: 100 Gold (3031) -> 1 Platinum (3035)")

        # ------------------------------------------------------------------
        # 2. Coin Exchange: 1 Platinum (3035) -> 100 Gold (3031)
        # ------------------------------------------------------------------
        s1.send(use_item((0xFFFF, c_slot, 0), 3035, 0, 0))
        drain_session(s1, 0.3)
        require(s1.inventory.get(c_slot) == (3031, 100), f"Expected 100 gold (3031, 100) in slot {c_slot}, got {s1.inventory.get(c_slot)}")
        passed += 1
        print(f"  [PASS 02/{total}] Coin Exchange: 1 Platinum (3035) -> 100 Gold (3031)")

        # ------------------------------------------------------------------
        # 3. Coin Exchange: 100 Platinum (3035) -> 1 Crystal (3043)
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        drain_session(s1, 0.2)
        send_words(s1, "/give 3035 100")
        drain_session(s1, 0.25)
        c_slot = find_inv_slot(s1, 3035)
        require(c_slot is not None and s1.inventory.get(c_slot) == (3035, 100), f"Expected 100 platinum in inventory, got {s1.inventory}")
        s1.send(use_item((0xFFFF, c_slot, 0), 3035, 0, 0))
        drain_session(s1, 0.3)
        require(s1.inventory.get(c_slot) == (3043, 1), f"Expected 1 crystal (3043, 1) in slot {c_slot}, got {s1.inventory.get(c_slot)}")
        passed += 1
        print(f"  [PASS 03/{total}] Coin Exchange: 100 Platinum (3035) -> 1 Crystal (3043)")

        # ------------------------------------------------------------------
        # 4. Coin Exchange: 1 Crystal (3043) -> 100 Platinum (3035)
        # ------------------------------------------------------------------
        s1.send(use_item((0xFFFF, c_slot, 0), 3043, 0, 0))
        drain_session(s1, 0.3)
        require(s1.inventory.get(c_slot) == (3035, 100), f"Expected 100 platinum (3035, 100) in slot {c_slot}, got {s1.inventory.get(c_slot)}")
        passed += 1
        print(f"  [PASS 04/{total}] Coin Exchange: 1 Crystal (3043) -> 100 Platinum (3035)")

        # ------------------------------------------------------------------
        # 5. Helmet of the Ancients 7-piece assembly (3222..3228 -> 3229)
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        drain_session(s1, 0.2)
        send_words(s1, "/give 3222 1")  # First piece goes into direct hand slot
        drain_session(s1, 0.15)
        send_words(s1, "/give 2854 1")  # Backpack in slot 3 for remaining 6 pieces
        drain_session(s1, 0.15)
        s1.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        drain_session(s1, 0.15)
        for pid in range(3223, 3229):
            send_words(s1, f"/give {pid} 1")
            drain_session(s1, 0.1)
        idx = len(s1.text_messages)
        slot_with_piece = None
        for sl, val in s1.inventory.items():
            if val and 3222 <= val[0] <= 3228:
                slot_with_piece = (sl, val[0])
                break
        require(slot_with_piece is not None, f"Expected a HOTA piece in inventory slots, got {s1.inventory}")
        s1.send(use_item((0xFFFF, slot_with_piece[0], 0), slot_with_piece[1], 0, 0))
        msg = wait_for_msg(s1, idx, "assembled the Helmet of the Ancients")
        has_hota = (find_inv_slot(s1, 3229) is not None) or any(
            it[0] == 3229 for c in s1.containers.values() for it in c.get("items", [])
        )
        require(has_hota, f"Expected assembled HotA (3229) in inventory/backpack, got {s1.inventory} / {s1.containers}")
        passed += 1
        print(f"  [PASS 05/{total}] HotA 7-Piece Assembly (3222..3228 -> 3229): {msg!r}")

        # ------------------------------------------------------------------
        # 6. HotA Ruby Infusion (3229 + 3030 -> 3230 Full HotA)
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        send_words(s1, "/give 3229 1")
        send_words(s1, "/give 3030 1")
        drain_session(s1, 0.25)
        hota_slot = find_inv_slot(s1, 3229)
        ruby_slot = find_inv_slot(s1, 3030)
        require(hota_slot is not None and ruby_slot is not None, f"Expected 3229 & 3030 in inventory, got {s1.inventory}")
        s1.send(use_with_pkt((0xFFFF, ruby_slot, 0), 3030, 0, (0xFFFF, hota_slot, 0), 3229, 0))
        drain_session(s1, 0.3)
        require(find_inv_slot(s1, 3230) is not None, f"Expected Full HotA (3230) in inventory, got {s1.inventory}")
        passed += 1
        print(f"  [PASS 06/{total}] HotA Small Ruby Infusion (3229 + 3030 -> 3230 Full HotA)")

        # ------------------------------------------------------------------
        # 7. Spellbook (3059) Text Window (0x96)
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        send_words(s1, "/learnspell exura")
        send_words(s1, "/give 3059 1")
        drain_session(s1, 0.3)
        tw_idx = len(s1.text_windows)
        sb_slot = find_inv_slot(s1, 3059)
        require(sb_slot is not None, f"Expected Spellbook (3059) in inventory, got {s1.inventory}")
        s1.send(use_item((0xFFFF, sb_slot, 0), 3059, 0, 0))
        deadline = time.time() + 2.5
        while time.time() < deadline and len(s1.text_windows) <= tw_idx:
            drain_session(s1, 0.05)
        require(len(s1.text_windows) > tw_idx, "Expected 0x96 SERVER_TEXT_WINDOW for Spellbook (3059)")
        _, _, _, sb_text, _ = s1.text_windows[-1]
        require("Spells learned:" in sb_text and "exura" in sb_text.lower(), f"Unexpected spellbook text: {sb_text!r}")
        passed += 1
        print(f"  [PASS 07/{total}] Spellbook (3059) 0x96 Text Window ({len(sb_text)} chars)")

        # ------------------------------------------------------------------
        # 8. Writable Scroll (2815) Write (0x89) & Re-Read (0x96)
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        send_words(s1, "/give 2815 1")
        drain_session(s1, 0.25)
        scr_slot = find_inv_slot(s1, 2815)
        require(scr_slot is not None, f"Expected Scroll (2815) in inventory, got {s1.inventory}")
        tw_idx = len(s1.text_windows)
        s1.send(use_item((0xFFFF, scr_slot, 0), 2815, 0, 0))
        deadline = time.time() + 2.5
        while time.time() < deadline and len(s1.text_windows) <= tw_idx:
            drain_session(s1, 0.05)
        require(len(s1.text_windows) > tw_idx, "Expected 0x96 SERVER_TEXT_WINDOW for Scroll (2815)")
        wid = s1.text_windows[-1][0]
        idx = len(s1.text_messages)
        note_text = "TibiaESP 7.70 Scroll Inscription!"
        s1.send(struct.pack("<BI", 0x89, wid) + pack_string(note_text))
        wait_for_msg(s1, idx, "You have written on the document.")
        # Re-open scroll and verify persisted text
        tw_idx2 = len(s1.text_windows)
        s1.send(use_item((0xFFFF, scr_slot, 0), 2815, 0, 0))
        deadline = time.time() + 2.5
        while time.time() < deadline and len(s1.text_windows) <= tw_idx2:
            drain_session(s1, 0.05)
        require(len(s1.text_windows) > tw_idx2, "Expected 0x96 SERVER_TEXT_WINDOW on re-read")
        require(s1.text_windows[-1][3] == note_text, f"Expected {note_text!r}, got {s1.text_windows[-1][3]!r}")
        passed += 1
        print(f"  [PASS 08/{total}] Writable Scroll (2815) 0x89 Write & 0x96 Re-Read: {note_text!r}")

        # ------------------------------------------------------------------
        # ------------------------------------------------------------------
        # 9. Musical Instrument: Lyre (2949) -> Green Sound Notes (Effect 18 -> wire 19)
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        send_words(s1, "/give 2949 1")
        drain_session(s1, 0.25)
        lyre_slot = find_inv_slot(s1, 2949)
        require(lyre_slot is not None, f"Expected Lyre (2949) in inventory, got {s1.inventory}")
        eff_idx = len(s1.magic_effects)
        s1.send(use_item((0xFFFF, lyre_slot, 0), 2949, 0, 0))
        drain_session(s1, 0.3)
        new_effs = [eff for pos, eff in s1.magic_effects[eff_idx:]]
        require(19 in new_effs or 18 in new_effs, f"Expected green sound effect (19/18) from Lyre, got {new_effs}")
        passed += 1
        print(f"  [PASS 09/{total}] Musical Instrument Lyre (2949) -> Green Notes Effect ({new_effs})")

        # ------------------------------------------------------------------
        # 10. Musical Instrument: War Horn (2958) -> Purple Sound Notes (Effect 22 -> wire 23)
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        send_words(s1, "/give 2958 1")
        drain_session(s1, 0.25)
        horn_slot = find_inv_slot(s1, 2958)
        require(horn_slot is not None, f"Expected War Horn (2958) in inventory, got {s1.inventory}")
        eff_idx = len(s1.magic_effects)
        s1.send(use_item((0xFFFF, horn_slot, 0), 2958, 0, 0))
        drain_session(s1, 0.3)
        new_effs = [eff for pos, eff in s1.magic_effects[eff_idx:]]
        require(23 in new_effs or 22 in new_effs, f"Expected purple sound effect (23/22) from War Horn, got {new_effs}")
        passed += 1
        print(f"  [PASS 10/{total}] Musical Instrument War Horn (2958) -> Purple Notes Effect ({new_effs})")

        # ------------------------------------------------------------------
        # 11. Torch (2920 <-> 2921) Light Toggle & 0x8D Creature Light
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        send_words(s1, "/give 2920 1")
        drain_session(s1, 0.25)
        t_slot = find_inv_slot(s1, 2920)
        require(t_slot is not None, f"Expected Torch (2920) in inventory, got {s1.inventory}")
        s1.send(use_item((0xFFFF, t_slot, 0), 2920, 0, 0))
        drain_session(s1, 0.3)
        require(s1.inventory.get(t_slot) == (2921, 0), f"Expected lit torch (2921) in slot {t_slot}, got {s1.inventory.get(t_slot)}")
        require(s1.creature_lights.get(s1.player_id, (0, 0))[0] > 0, f"Expected player light > 0 when torch lit, got {s1.creature_lights.get(s1.player_id)}")
        s1.send(use_item((0xFFFF, t_slot, 0), 2921, 0, 0))
        drain_session(s1, 0.3)
        require(s1.inventory.get(t_slot) == (2920, 0), f"Expected extinguished torch (2920) in slot {t_slot}, got {s1.inventory.get(t_slot)}")
        passed += 1
        print(f"  [PASS 11/{total}] Torch (2920 <-> 2921) Light Toggle & 0x8D Creature Light")

        # ------------------------------------------------------------------
        # 12. Wheat (3605) on Millstone (1943) -> Flour (3603)
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        send_words(s1, "/give 3605 1")
        drain_session(s1, 0.25)
        w_slot = find_inv_slot(s1, 3605)
        require(w_slot is not None and s1.inventory.get(w_slot) == (3605, 1), f"Expected Wheat (3605, 1) in inventory, got {s1.inventory}")
        idx = len(s1.text_messages)
        s1.send(use_with_pkt((0xFFFF, w_slot, 0), 3605, 0, s1.pos, 1943, 1))
        msg = wait_for_msg(s1, idx, "You grind the wheat into flour.")
        require(s1.inventory.get(w_slot) == (3603, 1), f"Expected Flour (3603, 1) in slot {w_slot}, got {s1.inventory.get(w_slot)}")
        passed += 1
        print(f"  [PASS 12/{total}] Wheat (3605) on Millstone (1943) -> Flour (3603): {msg!r}")

        # ------------------------------------------------------------------
        # 13. Fill Mug with Water (2880:0 -> 2880:1) & Mix Flour (3603) -> Dough (3604)
        # ------------------------------------------------------------------
        send_words(s1, "/give 2880 1")  # Empty mug (subtype 0)
        drain_session(s1, 0.25)
        m_slot = find_inv_slot(s1, 2880)
        require(m_slot is not None, f"Expected Mug (2880) in inventory, got {s1.inventory}")
        # Fill mug from water source (4597)
        s1.send(use_with_pkt((0xFFFF, m_slot, 0), 2880, 0, s1.pos, 4597, 0))
        drain_session(s1, 0.25)
        require(s1.inventory.get(m_slot) == (2880, 1), f"Expected Water Mug (2880, 1) after filling, got {s1.inventory.get(m_slot)}")
        idx = len(s1.text_messages)
        s1.send(use_with_pkt((0xFFFF, w_slot, 0), 3603, 0, (0xFFFF, m_slot, 0), 2880, 0))
        msg = wait_for_msg(s1, idx, "You make dough.")
        require(s1.inventory.get(w_slot) == (3604, 1), f"Expected Dough (3604, 1) in slot {w_slot}, got {s1.inventory.get(w_slot)}")
        require(s1.inventory.get(m_slot) == (2880, 0), f"Expected Empty Mug (2880, 0) in slot {m_slot}, got {s1.inventory.get(m_slot)}")
        passed += 1
        print(f"  [PASS 13/{total}] Fill Water Mug (2880:1) + Flour (3603) -> Lump of Dough (3604): {msg!r}")

        # ------------------------------------------------------------------
        # 14. Lump of Dough (3604) on Oven (2535) -> Bread (3600)
        # ------------------------------------------------------------------
        idx = len(s1.text_messages)
        s1.send(use_with_pkt((0xFFFF, w_slot, 0), 3604, 0, s1.pos, 2535, 1))
        msg = wait_for_msg(s1, idx, "You bake the dough into bread.")
        require(s1.inventory.get(w_slot) == (3600, 1), f"Expected Bread (3600, 1) in slot {w_slot}, got {s1.inventory.get(w_slot)}")
        passed += 1
        print(f"  [PASS 14/{total}] Lump of Dough (3604) on Oven (2535) -> Bread (3600): {msg!r}")

        # ------------------------------------------------------------------
        # 15. Fishing Rod (3483) Without Worms & With Worms (3492) -> Fish (3578)
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        send_words(s1, "/give 3483 1")
        drain_session(s1, 0.25)
        rod_slot = find_inv_slot(s1, 3483)
        require(rod_slot is not None, f"Expected Fishing Rod (3483) in inventory, got {s1.inventory}")
        idx = len(s1.text_messages)
        s1.send(use_with_pkt((0xFFFF, rod_slot, 0), 3483, 0, (s1.pos[0] + 1, s1.pos[1], s1.pos[2]), 4597, 0))
        msg_noworms = wait_for_msg(s1, idx, "You need worms to fish.")
        send_words(s1, "/give 3492 20")
        send_words(s1, "/skill fishing 90")
        drain_session(s1, 0.25)
        caught = False
        for _ in range(10):
            idx = len(s1.text_messages)
            s1.send(use_with_pkt((0xFFFF, rod_slot, 0), 3483, 0, (s1.pos[0] + 1, s1.pos[1], s1.pos[2]), 4597, 0))
            drain_session(s1, 0.2)
            if find_msg(s1, idx, "You caught a fish."):
                caught = True
                break
        require(caught, "Expected to catch a fish within 10 attempts at skill 90")
        passed += 1
        print(f"  [PASS 15/{total}] Fishing Rod (3483): {msg_noworms!r} -> caught Fish (3578) with worms")

        # ------------------------------------------------------------------
        # 16. Bear Trap (3481 -> 3482) Arm on Ground & Step Damage
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        send_words(s1, "/tp 32096 32215 7")
        send_words(s2, "/tp 32098 32215 7")
        send_words(s1, "/clean")
        send_words(s2, "!fullheal")
        pump_sessions([s1, s2], 0.35)
        send_words(s1, "/give 3481 1")
        drain_session(s1, 0.25)
        tr_slot = find_inv_slot(s1, 3481)
        require(tr_slot is not None, f"Expected Trap (3481) in inventory, got {s1.inventory}")
        trap_pos = (32097, 32215, 7)
        s1.send(move_thing((0xFFFF, tr_slot, 0), 3481, 0, trap_pos, 1))
        pump_sessions([s1, s2], 0.3)
        # Arm the closed bear trap (3481 -> 3482) on trap_pos
        s1.send(use_item(trap_pos, 3481, 1, 0))
        pump_sessions([s1, s2], 0.3)
        hp_before = s2.stats["health"]
        idx = len(s2.text_messages)
        # Test2 walks West (0x68) onto trap_pos (32097, 32215, 7)
        s2.send(b"\x68")
        pump_sessions([s1, s2], 0.5)
        require(s2.pos == trap_pos, f"Expected Test2 at {trap_pos}, got {s2.pos}")
        wait_for_msg(s2, idx, "Ouch! You stepped on a trap.")
        hp_after = s2.stats["health"]
        require(hp_after < hp_before, f"Expected trap damage on Test2 ({hp_after} < {hp_before})")
        send_words(s1, "/clean")
        send_words(s2, "!fullheal")
        pump_sessions([s1, s2], 0.25)
        passed += 1
        print(f"  [PASS 16/{total}] Bear Trap (3481 -> 3482) Armed & Step Damage (HP {hp_before} -> {hp_after})")

        # ------------------------------------------------------------------
        # 17. Request Outfit Dialog (0xD2 -> 0xC8 SERVER_OPEN_OUTFIT_DIALOG)
        # ------------------------------------------------------------------
        od_idx = len(s1.outfit_dialogs)
        s1.send(b"\xD2")
        deadline = time.time() + 2.5
        while time.time() < deadline and len(s1.outfit_dialogs) <= od_idx:
            drain_session(s1, 0.05)
        require(len(s1.outfit_dialogs) > od_idx, "Expected 0xC8 SERVER_OPEN_OUTFIT_DIALOG")
        dlg = s1.outfit_dialogs[-1]
        require(dlg["start_looktype"] == 128 and dlg["end_looktype"] == 131, f"Expected male outfit range 128..131, got {dlg}")
        passed += 1
        print(f"  [PASS 17/{total}] Request Outfit Dialog (0xD2 -> 0xC8): range {dlg['start_looktype']}..{dlg['end_looktype']}")

        # ------------------------------------------------------------------
        # 18. Set Outfit (0xD3 -> 0x8E SERVER_CREATURE_OUTFIT Broadcast)
        # ------------------------------------------------------------------
        s1.send(struct.pack("<BHBBBB", 0xD3, 131, 114, 94, 79, 20))
        pump_sessions([s1, s2], 0.35)
        require(s1.creature_outfits.get(s1.player_id, (0,))[0] == 131, f"Expected looktype 131 on s1, got {s1.creature_outfits.get(s1.player_id)}")
        require(s2.creature_outfits.get(s1.player_id, (0,))[0] == 131, f"Expected looktype 131 on s2, got {s2.creature_outfits.get(s1.player_id)}")
        passed += 1
        print(f"  [PASS 18/{total}] Set Outfit (0xD3 -> 0x8E Broadcast): looktype=131")

        # ------------------------------------------------------------------
        # 19. Female Outfit (138) Pronoun ("She is") in Look-At (0x8C)
        # ------------------------------------------------------------------
        s2.send(struct.pack("<BHBBBB", 0xD3, 138, 10, 20, 30, 40))
        pump_sessions([s1, s2], 0.3)
        idx = len(s1.text_messages)
        s1.send(look_at_pkt(s2.pos, 99, 1))
        look_msg = wait_for_msg(s1, idx, "You see Test2")
        require("She is" in look_msg, f"Expected 'She is' for female looktype 138, got {look_msg!r}")
        # Restore male looktype 128 on both
        s1.send(struct.pack("<BHBBBB", 0xD3, 128, 78, 69, 58, 76))
        s2.send(struct.pack("<BHBBBB", 0xD3, 128, 78, 69, 58, 76))
        pump_sessions([s1, s2], 0.25)
        passed += 1
        print(f"  [PASS 19/{total}] Female Outfit (138) Look-At Pronoun: {look_msg!r}")

        # ------------------------------------------------------------------
        # 20. Party Invite (0xA3) & Revoke (0xA5) Shields
        # ------------------------------------------------------------------
        s1.send(struct.pack("<BI", 0xA3, s2.player_id))
        pump_sessions([s1, s2], 0.35)
        require(s1.creature_shields.get(s1.player_id) == 1 and s1.creature_shields.get(s2.player_id) == 1, f"Expected leader shields 1, got {s1.creature_shields}")
        require(s2.creature_shields.get(s1.player_id) == 2, f"Expected invitee s2 to see shield 2 on leader s1, got {s2.creature_shields}")
        s1.send(struct.pack("<BI", 0xA5, s2.player_id))
        pump_sessions([s1, s2], 0.35)
        require(s1.creature_shields.get(s1.player_id) == 0 and s1.creature_shields.get(s2.player_id) == 0, f"Expected shields 0 after revoke, got {s1.creature_shields}")
        passed += 1
        print(f"  [PASS 20/{total}] Party Invite (0xA3) & Revoke (0xA5) Shield Transitions")

        # ------------------------------------------------------------------
        # 21. Party Join (0xA4) & Shared Experience Toggle (0xA8)
        # ------------------------------------------------------------------
        s1.send(struct.pack("<BI", 0xA3, s2.player_id))
        pump_sessions([s1, s2], 0.3)
        idx = len(s1.text_messages)
        s2.send(struct.pack("<BI", 0xA4, s1.player_id))
        pump_sessions([s1, s2], 0.35)
        wait_for_msg(s1, idx, "Test2 has joined the party.")
        require(s1.creature_shields.get(s1.player_id) == 4 and s1.creature_shields.get(s2.player_id) == 3, f"Expected shields 4 & 3, got {s1.creature_shields}")
        idx = len(s1.text_messages)
        s1.send(struct.pack("<BB", 0xA8, 1))
        pump_sessions([s1, s2], 0.35)
        wait_for_msg(s1, idx, "Shared Experience has been activated.")
        require(s1.creature_shields.get(s1.player_id) == 6 and s1.creature_shields.get(s2.player_id) == 5, f"Expected shared XP shields 6 & 5, got {s1.creature_shields}")
        passed += 1
        print(f"  [PASS 21/{total}] Party Join (0xA4) & Shared Experience Toggle (0xA8 -> Shields 6 & 5)")

        # ------------------------------------------------------------------
        # 22. Party Pass Leadership (0xA6) & Leave/Disband (0xA7)
        # ------------------------------------------------------------------
        idx = len(s2.text_messages)
        s1.send(struct.pack("<BI", 0xA6, s2.player_id))
        pump_sessions([s1, s2], 0.35)
        wait_for_msg(s2, idx, "Test2 is now the party leader.")
        idx = len(s1.text_messages)
        s2.send(b"\xA7")
        pump_sessions([s1, s2], 0.35)
        wait_for_msg(s1, idx, "The party has been disbanded.")
        require(s1.creature_shields.get(s1.player_id, 0) == 0, f"Expected shield 0 after disband, got {s1.creature_shields}")
        passed += 1
        print(f"  [PASS 22/{total}] Party Pass Leadership (0xA6) & Leave/Disband (0xA7)")

        # ------------------------------------------------------------------
        # 23. VIP Add (0xDC -> 0xD2), Nonexistent Error & Remove (0xDD)
        # ------------------------------------------------------------------
        vip_idx = len(s1.vip_entries)
        s1.send(b"\xDC" + pack_string("Test2"))
        drain_session(s1, 0.35)
        require(len(s1.vip_entries) > vip_idx, "Expected 0xD2 SERVER_VIP_ENTRY when adding Test2")
        vcid, vname, vonline = s1.vip_entries[-1]
        require(vname == "Test2" and vonline == 1, f"Expected ('Test2', 1), got {(vname, vonline)}")
        idx = len(s1.text_messages)
        s1.send(b"\xDC" + pack_string("NoSuchPlayer99"))
        wait_for_msg(s1, idx, "A player with this name does not exist.")
        s1.send(struct.pack("<BI", 0xDD, vcid))
        drain_session(s1, 0.25)
        passed += 1
        print(f"  [PASS 23/{total}] VIP Add (0xDC -> 0xD2 online=1), Nonexistent Check & Remove (0xDD)")

        # ------------------------------------------------------------------
        # 24. Secure Mode (0xA0 secure=1) Blocks Unmarked PvP Attack (0xA1)
        # ------------------------------------------------------------------
        send_words(s1, "/tp 32097 32215 7")
        send_words(s2, "/tp 32098 32215 7")
        send_words(s1, "/pk clear")
        send_words(s2, "/pk clear")
        pump_sessions([s1, s2], 0.3)
        s1.send(fight_modes(1, 0, 1))
        drain_session(s1, 0.1)
        idx = len(s1.text_messages)
        s1.send(attack_creature(s2.player_id))
        msg = wait_for_msg(s1, idx, "Turn secure mode off")
        passed += 1
        print(f"  [PASS 24/{total}] Secure Mode Blocks Unmarked PvP Attack: {msg!r}")

        # ------------------------------------------------------------------
        # 25. Unprovoked PvP White Skull (3) & Yellow Skull (1) Retaliation
        # ------------------------------------------------------------------
        s1.send(fight_modes(1, 0, 0))
        s2.send(fight_modes(1, 0, 1))
        pump_sessions([s1, s2], 0.1)
        s1.send(attack_creature(s2.player_id))
        pump_sessions([s1, s2], 0.35)
        require(s1.creature_skulls.get(s1.player_id) == 3, f"Expected SKULL_WHITE (3) on attacker s1, got {s1.creature_skulls}")
        # Test2 retaliates against skulled s1 even with secure_mode=1
        s2.send(attack_creature(s1.player_id))
        pump_sessions([s1, s2], 0.35)
        require(s1.creature_skulls.get(s2.player_id) == 1, f"Expected s1 to see SKULL_YELLOW (1) on retaliating s2, got {s1.creature_skulls}")
        s1.send(b"\xBE")
        s2.send(b"\xBE")
        send_words(s1, "/pk clear")
        send_words(s2, "/pk clear")
        send_words(s1, "!fullheal")
        send_words(s2, "!fullheal")
        pump_sessions([s1, s2], 0.3)
        passed += 1
        print(f"  [PASS 25/{total}] Unprovoked PvP White Skull (3) & Yellow Skull (1) Retaliation")

        # ------------------------------------------------------------------
        # 26. Auto-Chase Follow (0xA2 CLIENT_FOLLOW)
        # ------------------------------------------------------------------
        send_words(s1, "!cure")
        send_words(s1, "/tp 32097 32219 7")
        send_words(s2, "/tp 32097 32216 7")
        pump_sessions([s1, s2], 0.35)
        s1.send(struct.pack("<BI", 0xA2, s2.player_id))
        deadline = time.time() + 3.0
        while time.time() < deadline and max(abs(s1.pos[0] - s2.pos[0]), abs(s1.pos[1] - s2.pos[1])) > 1:
            pump_sessions([s1, s2], 0.1)
        require(max(abs(s1.pos[0] - s2.pos[0]), abs(s1.pos[1] - s2.pos[1])) <= 1, f"Expected s1 to chase adjacent to s2 {s2.pos}, got {s1.pos}")
        s1.send(b"\xBE")
        drain_session(s1, 0.2)
        passed += 1
        print(f"  [PASS 26/{total}] Auto-Chase Follow (0xA2): walked from (32097,32219) -> {s1.pos} adjacent to {s2.pos}")

        # ------------------------------------------------------------------
        # 27. Game-Chat Channel Join (0x98 -> 0xAC) & Broadcast (0x96 0x05)
        # ------------------------------------------------------------------
        s1.send(struct.pack("<BH", 0x98, 0x0004))
        s2.send(struct.pack("<BH", 0x98, 0x0004))
        pump_sessions([s1, s2], 0.35)
        require(0x0004 in s1.open_channels and 0x0004 in s2.open_channels, f"Expected channel 0x0004 open on both, got {s1.open_channels}, {s2.open_channels}")
        sp_idx = len(s2.speech)
        s1.send(struct.pack("<BBH", 0x96, 0x05, 0x0004) + pack_string("Hello Game-Chat 7.70!"))
        pump_sessions([s1, s2], 0.35)
        require(
            any(tt == 0x05 and "Hello Game-Chat 7.70!" in txt for _, speaker, tt, txt in s2.speech[sp_idx:]),
            f"Expected Test2 to receive channel message, got {s2.speech[sp_idx:]}",
        )
        passed += 1
        print(f"  [PASS 27/{total}] Game-Chat Channel (0x0004) Join (0xAC) & Broadcast")

        # ------------------------------------------------------------------
        # 28. Private Message Between Players (0x96 type 0x04)
        # ------------------------------------------------------------------
        sp_idx = len(s2.speech)
        s1.send(b"\x96\x04" + pack_string("Test2") + pack_string("Secret PM via 0x96!"))
        pump_sessions([s1, s2], 0.35)
        require(
            any(speaker == "Test" and "Secret PM via 0x96!" in txt for _, speaker, tt, txt in s2.speech[sp_idx:]),
            f"Expected Test2 to receive PM from Test, got {s2.speech[sp_idx:]}",
        )
        passed += 1
        print(f"  [PASS 28/{total}] Private Message (0x96 type 0x04): Test -> Test2")

        # ------------------------------------------------------------------
        # 29. NPC Cipfried Greeting ("hi") & Temple Heal ("heal")
        # ------------------------------------------------------------------
        send_words(s1, "/tp 32097 32219 7")
        send_words(s1, "/hp 10")
        drain_session(s1, 0.3)
        require(s1.stats["health"] == 10, f"Expected HP 10, got {s1.stats['health']}")
        sp_idx = len(s1.speech)
        send_words(s1, "hi")
        deadline = time.time() + 2.5
        while time.time() < deadline and not any(spk == "Cipfried" for _, spk, _, _ in s1.speech[sp_idx:]):
            drain_session(s1, 0.05)
        require(any(spk == "Cipfried" for _, spk, _, _ in s1.speech[sp_idx:]), f"Expected Cipfried greeting, got {s1.speech[sp_idx:]}")
        send_words(s1, "heal")
        deadline = time.time() + 2.5
        while time.time() < deadline and s1.stats["health"] < 65:
            drain_session(s1, 0.05)
        require(s1.stats["health"] >= 65, f"Expected Cipfried to heal HP >= 65, got {s1.stats['health']}")
        send_words(s1, "bye")
        drain_session(s1, 0.2)
        passed += 1
        print(f"  [PASS 29/{total}] NPC Cipfried Greeting & Temple Heal (HP 10 -> {s1.stats['health']})")

        # ------------------------------------------------------------------
        # 30. NPC Al Dee Buy & Sell Rapier ("hi", "rapier", "yes", "sell rapier", "yes", "bye")
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        send_words(s1, "/give 3031 50")
        send_words(s1, "/tp 32063 32181 7")
        drain_session(s1, 0.35)
        send_words(s1, "hi")
        drain_session(s1, 0.25)
        send_words(s1, "rapier")
        drain_session(s1, 0.25)
        send_words(s1, "yes")
        drain_session(s1, 0.3)
        # Verify Rapier (3272) was bought (in hand slot 5 or 6)
        has_rapier = any(v and v[0] == 3272 for v in s1.inventory.values())
        require(has_rapier, f"Expected Rapier (3272) in inventory after buying from Al Dee, got {s1.inventory}")
        send_words(s1, "sell rapier")
        drain_session(s1, 0.25)
        send_words(s1, "yes")
        drain_session(s1, 0.3)
        has_rapier_after = any(v and v[0] == 3272 for v in s1.inventory.values())
        require(not has_rapier_after, f"Expected Rapier (3272) sold back to Al Dee, got {s1.inventory}")
        send_words(s1, "bye")
        drain_session(s1, 0.2)
        passed += 1
        print(f"  [PASS 30/{total}] NPC Al Dee Buy & Sell Rapier (3272)")

        # ------------------------------------------------------------------
        # 31. Sacred Blessings (/bless all, /bless check, /bless remove)
        # ------------------------------------------------------------------
        idx = len(s1.text_messages)
        send_words(s1, "/bless all")
        wait_for_msg(s1, idx, "blessed with all 5 sacred blessings")
        idx = len(s1.text_messages)
        send_words(s1, "/bless check")
        b_msg = wait_for_msg(s1, idx, "Blessings: 5/5")
        idx = len(s1.text_messages)
        send_words(s1, "/bless remove")
        wait_for_msg(s1, idx, "All blessings removed.")
        passed += 1
        print(f"  [PASS 31/{total}] Sacred Blessings (/bless all, /bless check -> {b_msg!r}, /bless remove)")

        # ------------------------------------------------------------------
        # 32. Unstamped Parcel (3503) & Label (3507) Labeling (/label) & Stamping (/stamp -> 3504)
        # ------------------------------------------------------------------
        send_words(s1, "!clearinv")
        send_words(s1, "/give 3503 1")  # Unstamped parcel
        send_words(s1, "/give 3507 1")  # Label
        drain_session(s1, 0.25)
        idx = len(s1.text_messages)
        send_words(s1, "/label Test2")
        l_msg = wait_for_msg(s1, idx, "Labeled with: Test2")
        idx = len(s1.text_messages)
        send_words(s1, "/stamp")
        s_msg = wait_for_msg(s1, idx, "You stamped your parcel/letter.")
        has_stamped_parcel = any(v and v[0] == 3504 for v in s1.inventory.values())
        require(has_stamped_parcel, f"Expected Stamped Parcel (3504) in inventory after /stamp, got {s1.inventory}")
        passed += 1
        print(f"  [PASS 32/{total}] Parcel & Label (/label -> {l_msg!r}, /stamp -> 3504)")

        # Cleanup
        send_words(s1, "!clearinv")
        send_words(s2, "!clearinv")
        send_words(s1, "/tp 32097 32219 7")
        send_words(s2, "/tp 32098 32219 7")
        send_words(s1, "!fullheal")
        send_words(s2, "!fullheal")
        pump_sessions([s1, s2], 0.3)

    finally:
        safe_logout(s1)
        safe_logout(s2)

    print("=================================================================")
    print(f"  BATCH 10 COMPLETE: {passed}/{total} TESTS PASSED ON {host}!")
    print("=================================================================")
    return 0 if passed == total else 1


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("pos_host", nargs="?", default=None)
    parser.add_argument("--host", default=None)
    args = parser.parse_args()
    target_host = args.host or args.pos_host or "127.0.0.1"
    sys.exit(run_batch10(target_host))

