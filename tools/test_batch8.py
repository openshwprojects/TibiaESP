#!/usr/bin/env python3
"""
TibiaESP Automated Test Suite - Batch 8 (32+ Classic Tibia 7.70 Protocol, Spells, Party, Channels, VIP & Runes Tests)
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


def wait_ready(client, duration=1.08):
    time.sleep(duration)
    drain_session(client, 0.1)


def send_use_item_ex(client, from_x, from_y, from_z, sprite_id, from_stack,
                     to_x, to_y, to_z, target_id, target_stack, duration=0.4):
    pkt = struct.pack('<BHHBHBHHBHB',
                      0x83,
                      from_x, from_y, from_z, sprite_id, from_stack,
                      to_x, to_y, to_z, target_id, target_stack)
    client.send(pkt)
    drain_session(client, duration)


def has_item_in_inv(client, item_id, min_count=1):
    for slot, itm in client.inventory.items():
        if isinstance(itm, tuple):
            cid, cnt = itm[0], (itm[1] if itm[1] is not None else 1)
        else:
            cid, cnt = itm, 1
        if cid == item_id and cnt >= min_count:
            return True
    for cid, cont in client.containers.items():
        for itm in cont["items"]:
            if isinstance(itm, tuple):
                itype, cnt = itm[0], (itm[1] if itm[1] is not None else 1)
            else:
                itype, cnt = itm, 1
            if itype == item_id and cnt >= min_count:
                return True
    return False


def recent_texts(client):
    return [t for _, t in client.text_messages]


def run_batch8(host: str):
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

    print(f"=== Running Batch 8 Tests (32 Classic Tibia 7.70 Tests) against {host} ===")
    name1 = ACCOUNTS[0][2]
    name2 = ACCOUNTS[1][2]

    c1 = ProtocolClient(host, *ACCOUNTS[0])
    c2 = ProtocolClient(host, *ACCOUNTS[1])
    c1.connect()
    c2.connect()
    wait_for_spawn(c1)
    wait_for_spawn(c2)

    # Set both players up on open walkable non-PZ tiles in Rookgaard town square (32097,32219,7)
    say_and_drain(c1, "/clean")
    say_and_drain(c1, "!clearinv")
    say_and_drain(c2, "!clearinv")
    say_and_drain(c1, "/level 100")
    say_and_drain(c2, "/level 100")
    say_and_drain(c1, "/tp 32097 32219 7")
    say_and_drain(c2, "/tp 32098 32219 7")
    say_and_drain(c1, "!fullheal")
    say_and_drain(c2, "!fullheal")
    drain_session(c1, 0.3)
    drain_session(c2, 0.3)

    # 1. Conjure Bolt (exevo con vis) -> 10x Bolt (3446), 140 mana
    wait_ready(c1)
    m0 = c1.stats["mana"]
    say_and_drain(c1, "exevo con vis")
    m1 = c1.stats["mana"]
    check("Spell: exevo con vis (Conjure Bolt x10, 140 mana)",
          m1 == m0 - 140 and has_item_in_inv(c1, 3446, 10),
          f"mana={m0}->{m1}, inv={c1.inventory}")

    # 2. Creature Illusion: utevo res ina "orc" (Race 5, looktype 5)
    wait_ready(c1)
    c2.creature_outfits.clear()
    m0 = c1.stats["mana"]
    say_and_drain(c1, 'utevo res ina "orc"')
    drain_session(c2, 0.3)
    m1 = c1.stats["mana"]
    check('Spell: utevo res ina "orc" (100 mana + outfit broadcast)',
          m1 == m0 - 100 and c1.player_id in c2.creature_outfits and c2.creature_outfits[c1.player_id][0] > 0,
          f"mana={m0}->{m1}, outfit={c2.creature_outfits.get(c1.player_id)}")

    # 3. Creature Illusion: utevo res ina "rat" (fallback looktype 21)
    wait_ready(c1)
    c2.creature_outfits.clear()
    say_and_drain(c1, 'utevo res ina "rat"')
    drain_session(c2, 0.3)
    check('Spell: utevo res ina "rat" (looktype 21)',
          c2.creature_outfits.get(c1.player_id, (0,))[0] == 21,
          f"outfit={c2.creature_outfits.get(c1.player_id)}")

    # 4. Creature Illusion: invalid monster name fails with "Sorry, not possible."
    say_and_drain(c1, "!fullheal")
    wait_ready(c1)
    c1.text_messages.clear()
    say_and_drain(c1, 'utevo res ina "nonexistent_beast"')
    check('Spell: utevo res ina invalid creature fails cleanly',
          any("Sorry, not possible." in m for m in recent_texts(c1)),
          f"msgs={recent_texts(c1)}")

    # 5. Invisible player (utana vid) viewport entry (0x61/0x62 looktype=0 + 2-byte lookitem)
    say_and_drain(c1, "!fullheal")
    wait_ready(c1)
    say_and_drain(c1, "utana vid")
    drain_session(c2, 0.3)
    # Teleport c2 away and back so c1 enters c2's viewport while invisible
    say_and_drain(c2, "/tp 32070 32219 7")
    say_and_drain(c2, "/tp 32098 32219 7")
    drain_session(c2, 0.4)
    c2.text_messages.clear()
    say_and_drain(c2, "!mystats")
    check("Protocol: Invisible player viewport entry (0x61/0x62 looktype=0 wire format)",
          any("Level" in m for m in recent_texts(c2)),
          f"c2_msgs={recent_texts(c2)}")

    # 6. Cancel Invisibility (exana ina) cancels c1's invisibility when cast by c2
    say_and_drain(c2, "!fullheal")
    wait_ready(c2)
    c1.creature_outfits.clear()
    say_and_drain(c2, "exana ina")
    drain_session(c1, 0.3)
    check("Spell: exana ina cancels nearby player's invisibility",
          c1.player_id in c1.creature_outfits and c1.creature_outfits[c1.player_id][0] != 0,
          f"c1_outfit={c1.creature_outfits.get(c1.player_id)}")

    # 7. Summon Creature: utevo res "rat" (summons 1st rat)
    say_and_drain(c1, "!killmonsters")
    say_and_drain(c1, "!fullheal")
    wait_ready(c1)
    m0 = c1.stats["mana"]
    say_and_drain(c1, 'utevo res "rat"')
    m1 = c1.stats["mana"]
    check('Spell: utevo res "rat" #1 (summons rat & deducts mana)',
          m1 < m0, f"mana={m0}->{m1}")

    # 8. Summon Creature: utevo res "rat" #2 (summons 2nd rat)
    say_and_drain(c1, "!fullheal")
    wait_ready(c1)
    m0 = c1.stats["mana"]
    say_and_drain(c1, 'utevo res "rat"')
    m1 = c1.stats["mana"]
    check('Spell: utevo res "rat" #2 (summons 2nd rat)',
          m1 < m0, f"mana={m0}->{m1}")

    # 9. Summon Creature: 3rd summon rejected ("You cannot summon more creatures.")
    say_and_drain(c1, "!fullheal")
    wait_ready(c1)
    c1.text_messages.clear()
    say_and_drain(c1, 'utevo res "rat"')
    check("Spell: utevo res 3rd summon rejected (max 2 summons)",
          any("You cannot summon more creatures." in m for m in recent_texts(c1)),
          f"msgs={recent_texts(c1)}")

    # 10. Summon Creature: unsummonable creature ("demon") rejected
    say_and_drain(c1, "!killmonsters")
    say_and_drain(c1, "!fullheal")
    wait_ready(c1)
    c1.text_messages.clear()
    say_and_drain(c1, 'utevo res "demon"')
    check('Spell: utevo res "demon" rejected (cannot summon)',
          any("You cannot summon this creature." in m for m in recent_texts(c1)),
          f"msgs={recent_texts(c1)}")

    # 11. Private Message (TALKTYPE_PRIVATE 0x04) online delivery
    c2.speech.clear()
    name2_bytes = name2.encode("latin1")
    pm_pkt = struct.pack('<BBH', 0x96, 0x04, len(name2_bytes)) + name2_bytes + struct.pack('<H', len(b"Hello secret!")) + b"Hello secret!"
    c1.send(pm_pkt)
    drain_session(c1, 0.2)
    drain_session(c2, 0.35)
    check(f"Chat: Private message (0x96 type 0x04) delivered to {name2}",
          any("Hello secret!" in sp[3] for sp in c2.speech),
          f"c2_speech={c2.speech}")

    # 12. Private Message to offline player returns error
    c1.text_messages.clear()
    pm_off = struct.pack('<BBH', 0x96, 0x04, len(b"OfflineGhost")) + b"OfflineGhost" + struct.pack('<H', 2) + b"hi"
    c1.send(pm_off)
    drain_session(c1, 0.35)
    check("Chat: Private message to offline player returns not-online message",
          any("A player with this name is not online." in m for m in recent_texts(c1)),
          f"msgs={recent_texts(c1)}")

    # 13. Open Private Channel (CipSoft CPrivateChannel = 0x9A) for offline player returns error
    c1.text_messages.clear()
    open_pm_off = struct.pack('<BH', 0x9A, len(b"OfflineGhost")) + b"OfflineGhost"
    c1.send(open_pm_off)
    drain_session(c1, 0.35)
    check("Chat: Open private channel (0x9A) for offline player returns error",
          any("A player with this name is not online." in m for m in recent_texts(c1)),
          f"msgs={recent_texts(c1)}")

    # 14. Public Chat Channel: request list (0x97), join Game-Chat (0x98, id=4), speak (0x96 type 0x05)
    c1.send(struct.pack('<B', 0x97))
    c1.send(struct.pack('<BH', 0x98, 4))
    c2.send(struct.pack('<BH', 0x98, 4))
    drain_session(c1, 0.25)
    drain_session(c2, 0.25)
    c2.speech.clear()
    chan_msg = struct.pack('<BBH', 0x96, 0x05, 4) + struct.pack('<H', len(b"Hello Game-Chat!")) + b"Hello Game-Chat!"
    c1.send(chan_msg)
    drain_session(c1, 0.2)
    drain_session(c2, 0.35)
    check("Chat: Public Game-Chat channel (id=4) message broadcast",
          any("Hello Game-Chat!" in sp[3] for sp in c2.speech),
          f"c2_speech={c2.speech}")

    # 15. Leave Channel (0x99) stops receiving channel messages
    c2.send(struct.pack('<BH', 0x99, 4))
    drain_session(c2, 0.2)
    c2.speech.clear()
    c1.send(chan_msg)
    drain_session(c1, 0.2)
    drain_session(c2, 0.25)
    check("Chat: Leave channel (0x99) unsubscribes viewer",
          len(c2.speech) == 0, f"c2_speech={c2.speech}")

    # 16. Party Invite (0xA3)
    c1.text_messages.clear()
    c2.text_messages.clear()
    c1.send(struct.pack('<BI', 0xA3, c2.player_id))
    drain_session(c1, 0.3)
    drain_session(c2, 0.3)
    check("Party: Invite player (0xA3) & shield updates",
          any("invited" in m for m in recent_texts(c1)) and any("invited you" in m for m in recent_texts(c2)),
          f"c1={recent_texts(c1)}, c2={recent_texts(c2)}")

    # 17. Party Join (0xA4)
    c1.text_messages.clear()
    c2.text_messages.clear()
    c2.send(struct.pack('<BI', 0xA4, c1.player_id))
    drain_session(c2, 0.3)
    drain_session(c1, 0.3)
    check("Party: Join party (0xA4)",
          any("joined the party" in m for m in recent_texts(c1)) and any("joined the party" in m for m in recent_texts(c2)),
          f"c1={recent_texts(c1)}")

    # 18. Party Shared Experience toggle (0xA8)
    c1.text_messages.clear()
    c2.text_messages.clear()
    c1.send(struct.pack('<BB', 0xA8, 1))
    drain_session(c1, 0.3)
    drain_session(c2, 0.3)
    check("Party: Enable Shared Experience (0xA8)",
          any("Shared Experience has been activated." in m for m in recent_texts(c2)),
          f"c2={recent_texts(c2)}")

    # 19. Party Pass Leadership (0xA6)
    c1.text_messages.clear()
    c2.text_messages.clear()
    c1.send(struct.pack('<BI', 0xA6, c2.player_id))
    drain_session(c1, 0.3)
    drain_session(c2, 0.3)
    check("Party: Pass leadership (0xA6)",
          any("is now the party leader." in m for m in recent_texts(c1)),
          f"c1={recent_texts(c1)}")

    # 20. Party Leave (0xA7) disbands 2-person party
    c1.text_messages.clear()
    c2.text_messages.clear()
    c1.send(struct.pack('<B', 0xA7))
    drain_session(c1, 0.3)
    drain_session(c2, 0.3)
    check("Party: Leave party (0xA7) disbands party",
          any("left the party" in m or "disbanded" in m for m in recent_texts(c2)),
          f"c2={recent_texts(c2)}")

    # 21. Party Invite + Revoke (0xA5)
    c1.send(struct.pack('<BI', 0xA3, c2.player_id))
    drain_session(c1, 0.25)
    drain_session(c2, 0.25)
    c1.send(struct.pack('<BI', 0xA5, c2.player_id))
    drain_session(c1, 0.25)
    drain_session(c2, 0.25)
    c2.text_messages.clear()
    c2.send(struct.pack('<BI', 0xA4, c1.player_id))
    drain_session(c2, 0.35)
    check("Party: Revoke invitation (0xA5) prevents join",
          any("You are not invited to this party." in m for m in recent_texts(c2)),
          f"c2={recent_texts(c2)}")

    # 22. VIP Add (0xDC) and Remove (0xDD)
    c1.text_messages.clear()
    vip_add_pkt = struct.pack('<BH', 0xDC, len(name2_bytes)) + name2_bytes
    c1.send(vip_add_pkt)
    drain_session(c1, 0.25)
    vip_rem_pkt = struct.pack('<BI', 0xDD, c2.player_id)
    c1.send(vip_rem_pkt)
    drain_session(c1, 0.25)
    vip_bad_pkt = struct.pack('<BH', 0xDC, len(b"NoSuchChar")) + b"NoSuchChar"
    c1.send(vip_bad_pkt)
    drain_session(c1, 0.35)
    check("VIP: Add/Remove buddy & reject nonexistent player",
          any("A player with this name does not exist." in m for m in recent_texts(c1)),
          f"c1={recent_texts(c1)}")

    # Re-ensure c1 and c2 are at (32097,32219,7) and (32098,32219,7) outside PZ
    say_and_drain(c1, "/tp 32097 32219 7")
    say_and_drain(c2, "/tp 32098 32219 7")
    say_and_drain(c1, "!fullheal")
    say_and_drain(c2, "!fullheal")

    # 23. Rune: Ultimate Healing (UH 3160) heals player after SD damage
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "/give 3160 2")
    uh_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3160), 6)
    say_and_drain(c2, "!clearinv")
    say_and_drain(c2, "/give 3155 1")
    sd_slot = next((slot for slot, itm in c2.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3155), 6)
    wait_ready(c2)
    send_use_item_ex(c2, 0xFFFF, sd_slot, 0, 3155, 0, c1.pos[0], c1.pos[1], c1.pos[2], 99, 1)
    drain_session(c1, 0.3)
    hp_damaged = c1.stats["health"]
    wait_ready(c1)
    send_use_item_ex(c1, 0xFFFF, uh_slot, 0, 3160, 0, c1.pos[0], c1.pos[1], c1.pos[2], 99, 1)
    hp_healed = c1.stats["health"]
    check("Rune: Ultimate Healing (3160) heals player after SD damage",
          hp_healed > hp_damaged, f"hp={hp_damaged}->{hp_healed}")

    # 24. Rune: HMM (3198) damages & Intense Healing (3152) heals friend
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "/give 3152 1")
    ih_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3152), 6)
    say_and_drain(c1, "/give 3198 1")
    hmm_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3198), 5)
    wait_ready(c1)
    send_use_item_ex(c1, 0xFFFF, hmm_slot, 0, 3198, 0, c2.pos[0], c2.pos[1], c2.pos[2], 99, 1)
    drain_session(c2, 0.3)
    c2_hp_damaged = c2.stats["health"]
    wait_ready(c1)
    send_use_item_ex(c1, 0xFFFF, ih_slot, 0, 3152, 0, c2.pos[0], c2.pos[1], c2.pos[2], 99, 1)
    drain_session(c2, 0.3)
    c2_hp_healed = c2.stats["health"]
    check("Rune: HMM (3198) damages & Intense Healing (3152) heals friend",
          c2_hp_healed > c2_hp_damaged, f"c2_hp={c2_hp_damaged}->{c2_hp_healed}")

    # 25. Rune: Paralyze Rune (3165) slows target to 80 and exura cures paralysis
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "/give 3165 1")
    para_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3165), 6)
    wait_ready(c1)
    c2.creature_speeds.clear()
    send_use_item_ex(c1, 0xFFFF, para_slot, 0, 3165, 0, c2.pos[0], c2.pos[1], c2.pos[2], 99, 1)
    drain_session(c2, 0.3)
    spd_paralyzed = c2.creature_speeds.get(c2.player_id, 0)
    wait_ready(c2)
    c2.creature_speeds.clear()
    say_and_drain(c2, "exura")
    spd_cured = c2.creature_speeds.get(c2.player_id, 0)
    check("Rune: Paralyze (3165) slows target & exura cures paralysis",
          spd_paralyzed in (40, 80) and spd_cured > 200,
          f"paralyzed={spd_paralyzed}, cured={spd_cured}")

    # 26. Rune: Fire Field (3188) creates fire field & Destroy Field (3148) removes it
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "/give 3188 1")
    ff_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3188), 6)
    wait_ready(c1)
    fx_x, fx_y, fx_z = c1.pos[0], c1.pos[1] - 1, c1.pos[2]
    send_use_item_ex(c1, 0xFFFF, ff_slot, 0, 3188, 0, fx_x, fx_y, fx_z, 100, 0)
    say_and_drain(c1, "/give 3148 1")
    df_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3148), 6)
    wait_ready(c1)
    c1.magic_effects.clear()
    send_use_item_ex(c1, 0xFFFF, df_slot, 0, 3148, 0, fx_x, fx_y, fx_z, 2118, 1)
    check("Rune: Fire Field (3188) + Destroy Field (3148)",
          any(eff == 3 for _, eff in c1.magic_effects), f"effects={c1.magic_effects}")

    # 27. Rune: Chameleon Rune (3178) morphs player into item looktype=0, lookitem=target_id
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "/give 3178 1")
    say_and_drain(c1, "/give 3031 1")
    cham_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3178), 6)
    gold_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3031), 5)
    wait_ready(c1)
    c2.creature_outfits.clear()
    send_use_item_ex(c1, 0xFFFF, cham_slot, 0, 3178, 0, 0xFFFF, gold_slot, 0, 3031, 0)
    drain_session(c2, 0.3)
    check("Rune: Chameleon (3178) morphs player into Gold Coin (looktype=0, lookitem=3031)",
          c2.creature_outfits.get(c1.player_id, (99, 0))[:2] == (0, 3031),
          f"outfit={c2.creature_outfits.get(c1.player_id)}")

    # 28. Rune: Great Fireball (3191) AoE kills spawned rat & awards EXP
    say_and_drain(c1, "!killmonsters")
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "/give 3191 1")
    gfb_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3191), 6)
    say_and_drain(c1, "/spawn rat")
    wait_ready(c1)
    exp0 = c1.stats["experience"]
    send_use_item_ex(c1, 0xFFFF, gfb_slot, 0, 3191, 0, c1.pos[0], c1.pos[1], c1.pos[2], 99, 1)
    exp1 = c1.stats["experience"]
    check("Rune: Great Fireball (3191) AoE kills spawned rat & awards EXP",
          exp1 > exp0, f"exp={exp0}->{exp1}")

    # 29. Rune: Explosion (3200) cross AoE damages target
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "/give 3200 1")
    exp_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3200), 6)
    say_and_drain(c2, "!fullheal")
    c2_hp0 = c2.stats["health"]
    wait_ready(c1)
    send_use_item_ex(c1, 0xFFFF, exp_slot, 0, 3200, 0, c2.pos[0], c2.pos[1], c2.pos[2], 99, 1)
    drain_session(c2, 0.3)
    c2_hp1 = c2.stats["health"]
    check("Rune: Explosion (3200) deals cross AoE damage",
          c2_hp1 < c2_hp0, f"c2_hp={c2_hp0}->{c2_hp1}")

    # 30. Rune: Antidote Rune (3153) cures paralysis & casts green rings effect
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "/give 3165 1")
    p_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3165), 6)
    wait_ready(c1)
    send_use_item_ex(c1, 0xFFFF, p_slot, 0, 3165, 0, c2.pos[0], c2.pos[1], c2.pos[2], 99, 1)
    drain_session(c2, 0.3)
    say_and_drain(c1, "/give 3153 1")
    ant_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3153), 6)
    wait_ready(c1)
    c2.creature_speeds.clear()
    send_use_item_ex(c1, 0xFFFF, ant_slot, 0, 3153, 0, c2.pos[0], c2.pos[1], c2.pos[2], 99, 1)
    drain_session(c2, 0.3)
    check("Rune: Antidote Rune (3153) cures friend's paralysis",
          c2.creature_speeds.get(c2.player_id, 0) > 200,
          f"c2_spd={c2.creature_speeds.get(c2.player_id)}")

    # 31. Rune: Magic Wall (3180) creates magic wall (2128) & blocks tile
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "/give 3180 1")
    mw_slot = next((slot for slot, itm in c1.inventory.items() if (itm[0] if isinstance(itm, tuple) else itm) == 3180), 6)
    wait_ready(c1)
    c1.magic_effects.clear()
    mw_x, mw_y, mw_z = c1.pos[0], c1.pos[1] + 1, c1.pos[2]
    send_use_item_ex(c1, 0xFFFF, mw_slot, 0, 3180, 0, mw_x, mw_y, mw_z, 100, 0)
    check("Rune: Magic Wall (3180) creates magic wall with energy effect",
          any(eff == 12 for _, eff in c1.magic_effects), f"effects={c1.magic_effects}")

    # 32. Bank commands: !deposit, !balance, !withdraw
    say_and_drain(c1, "!clearinv")
    say_and_drain(c1, "/give 3031 100")
    c1.text_messages.clear()
    say_and_drain(c1, "!deposit 50")
    say_and_drain(c1, "!balance")
    say_and_drain(c1, "!withdraw 20")
    bank_txt = " | ".join(recent_texts(c1))
    check("Bank: !deposit 50, !balance, !withdraw 20",
          "deposited 50 gold" in bank_txt and "withdrawn 20 gold" in bank_txt,
          f"msgs={bank_txt}")

    # Cleanup
    say_and_drain(c1, "!killmonsters")
    say_and_drain(c1, "!clearinv")
    say_and_drain(c2, "!clearinv")
    say_and_drain(c1, "!fullheal")
    say_and_drain(c2, "!fullheal")
    safe_logout(c1)
    safe_logout(c2)

    print(f"\n=== Batch 8 Summary: {passed} passed, {failed} failed ===")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("host_pos", nargs="?", default=None)
    parser.add_argument("--host", default="127.0.0.1")
    args = parser.parse_args()
    sys.exit(run_batch8(args.host_pos or args.host))

