#!/usr/bin/env python3
"""Focused tests for the fixed-memory original Rookgaard NPC catalogue."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]
SERVER_ROOT = REPO_ROOT / "server"
MAP_ROOT = REPO_ROOT / "data" / "realots-map"


HARNESS_SOURCE = r'''
#include "npc_catalog.h"

#include <iostream>
#include <string.h>

static void print_reply(const char* label, const NpcDefinition* npc,
                        unsigned situation, const char* text,
                        unsigned level, unsigned sex, unsigned premium)
{
    NpcReplyContext context;
    context.player_name = "Test";
    context.level = (unsigned short)level;
    context.sex = (unsigned char)sex;
    context.premium = (unsigned char)premium;
    char response[256];
    int idle = 0;
    int matched = npc_catalog_reply(npc, (unsigned char)situation, &context,
                                    text, response, sizeof(response), &idle);
    std::cout << label << '=' << matched << ',' << idle << ',' << response
              << '\n';
}

int main(int argc, char** argv)
{
    if (argc != 2 || !npc_catalog_init(argv[1])) {
        std::cerr << npc_catalog_last_error() << '\n';
        return 2;
    }
    std::cout << "catalog=" << npc_catalog_ready() << ','
              << npc_catalog_count() << '\n';

    const NpcDefinition* first = npc_catalog_at(0);
    const NpcDefinition* seymour = npc_catalog_find_name("SEYMOUR");
    const NpcDefinition* oracle = npc_catalog_find_name("oracle");
    const NpcDefinition* norma = npc_catalog_find_name("Norma");
    const NpcDefinition* dixi = npc_catalog_find_name("dixi");
    const NpcDefinition* blind = npc_catalog_find_name("Blind Orc");
    if (!first || !seymour || !oracle || !norma || !dixi || !blind) {
        std::cerr << npc_catalog_last_error() << '\n';
        return 3;
    }
    std::cout << "first=" << first->file_name << ',' << first->name << '\n';
    std::cout << "seymour=" << seymour->home_x << ',' << seymour->home_y
              << ',' << (unsigned)seymour->home_z << ','
              << seymour->outfit.look_type << ','
              << (unsigned)seymour->outfit.colors[0] << ','
              << (unsigned)seymour->outfit.colors[1] << ','
              << (unsigned)seymour->outfit.colors[2] << ','
              << (unsigned)seymour->outfit.colors[3] << ','
              << seymour->go_strength << ',' << seymour->speed << '\n';
    std::cout << "oracle=" << oracle->outfit.look_type << ','
              << oracle->outfit.look_item << ',' << oracle->home_x << ','
              << oracle->home_y << ',' << (unsigned)oracle->home_z << '\n';

    print_reply("hello", seymour, NPC_SITUATION_ADDRESS, "hello", 1,
                NPC_SEX_MALE, 0);
    print_reply("hi_alias", seymour, NPC_SITUATION_ADDRESS, "hi", 1,
                NPC_SEX_MALE, 0);
    print_reply("job", seymour, NPC_SITUATION_DEFAULT, "job", 1,
                NPC_SEX_MALE, 0);
    print_reply("bye", seymour, NPC_SITUATION_DEFAULT, "bye", 1,
                NPC_SEX_MALE, 0);
    print_reply("busy", seymour, NPC_SITUATION_BUSY, "hi", 1,
                NPC_SEX_MALE, 0);
    print_reply("oracle_child", oracle, NPC_SITUATION_ADDRESS, "hi", 1,
                NPC_SEX_MALE, 0);
    print_reply("oracle_level8", oracle, NPC_SITUATION_ADDRESS, "hello", 8,
                NPC_SEX_MALE, 0);
    print_reply("free_shop", norma, NPC_SITUATION_ADDRESS, "hi", 1,
                NPC_SEX_MALE, 0);
    print_reply("premium_shop", norma, NPC_SITUATION_ADDRESS, "hello", 1,
                NPC_SEX_MALE, 1);
    print_reply("male", dixi, NPC_SITUATION_ADDRESS, "hi", 1,
                NPC_SEX_MALE, 0);
    print_reply("blind_fallback", blind, NPC_SITUATION_ADDRESS, "hi", 1,
                NPC_SEX_MALE, 0);
    print_reply("idle_noise", seymour, NPC_SITUATION_ADDRESS, "job", 1,
                NPC_SEX_MALE, 0);
    return 0;
}
'''


def find_gxx():
    candidates = []
    configured = os.environ.get("CXX")
    if configured:
        candidates.append(shutil.which(configured) or configured)
    candidates.extend((
        shutil.which("g++"),
        Path("C:/msys64/ucrt64/bin/g++.exe"),
        Path("C:/msys64/mingw64/bin/g++.exe"),
        Path("W:/TOOLS/msys64/ucrt64/bin/g++.exe"),
        Path("W:/TOOLS/msys64/mingw64/bin/g++.exe"),
    ))
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return Path(candidate).resolve()
    return None


class NpcCatalogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = find_gxx()
        if compiler is None:
            raise unittest.SkipTest("g++ is required for NPC catalogue tests")
        if not (MAP_ROOT / "npc").is_dir():
            raise unittest.SkipTest("data/realots-map/npc is required")

        cls._temporary_files = []
        source_file = tempfile.NamedTemporaryFile(
            mode="w", encoding="utf-8", suffix=".cpp",
            prefix="tibiaesp-npc-catalog-", delete=False,
        )
        with source_file:
            source_file.write(HARNESS_SOURCE)
        source = Path(source_file.name)
        executable = source.with_suffix(".exe" if os.name == "nt" else ".bin")
        cls._temporary_files.extend((source, executable))
        environment = os.environ.copy()
        environment["PATH"] = str(compiler.parent) + os.pathsep + environment.get("PATH", "")
        subprocess.run((
            str(compiler), "-std=c++98", "-O2", "-Wall", "-Wextra",
            "-pedantic", "-I", str(SERVER_ROOT), str(source),
            str(SERVER_ROOT / "npc_catalog.cpp"), "-o", str(executable),
        ), check=True, cwd=REPO_ROOT, env=environment)
        completed = subprocess.run(
            (str(executable), str(MAP_ROOT)), check=True, cwd=REPO_ROOT,
            env=environment, text=True, capture_output=True,
        )
        cls.rows = {}
        for line in completed.stdout.splitlines():
            key, value = line.split("=", 1)
            cls.rows[key] = value

    @classmethod
    def tearDownClass(cls):
        for path in getattr(cls, "_temporary_files", ()):
            try:
                path.unlink()
            except FileNotFoundError:
                pass

    def test_world_index_is_complete_and_deterministic(self):
        self.assertEqual(self.rows["catalog"], "1,337")
        # sorted by home position (z, x, y) for the spatial index
        self.assertEqual(self.rows["first"], "thanita.npc,Thanita")

    def test_source_spawn_and_outfit_metadata(self):
        self.assertEqual(
            self.rows["seymour"],
            "32103,32195,7,128,115,69,87,116,5,90",
        )
        self.assertEqual(self.rows["oracle"], "0,2031,32104,32190,6")

    def test_address_alias_and_direct_conversation(self):
        self.assertEqual(self.rows["hello"], "1,0,Hello, Test. What do you need?")
        self.assertEqual(self.rows["hi_alias"], self.rows["hello"])
        self.assertEqual(self.rows["job"], "1,0,I am the master of this fine academy.")
        self.assertEqual(
            self.rows["bye"],
            "1,1,Good bye! And remember: No running up and down in the academy!",
        )

    def test_busy_and_source_conditions(self):
        self.assertEqual(
            self.rows["busy"],
            "1,0,Test, I am already talking to somebody else! Please wait until it is your turn.",
        )
        self.assertEqual(
            self.rows["oracle_child"],
            "1,1,CHILD! COME BACK WHEN YOU HAVE GROWN UP!",
        )
        self.assertEqual(
            self.rows["oracle_level8"],
            "1,0,Test, ARE YOU PREPARED TO FACE YOUR DESTINY?",
        )
        self.assertEqual(
            self.rows["free_shop"],
            "1,1,I'm sorry Test, but I only serve premium account customers.",
        )
        self.assertEqual(
            self.rows["premium_shop"],
            "1,0,Hello, hello, Test! Please come in, look, and buy!",
        )
        self.assertEqual(
            self.rows["male"],
            "1,0,Hello, Sir. How may I help you, Test.",
        )

    def test_address_fallback_does_not_unlock_normal_topics(self):
        self.assertEqual(self.rows["blind_fallback"], "1,1,Buta humak!")
        self.assertEqual(self.rows["idle_noise"], "1,1,")


if __name__ == "__main__":
    unittest.main(verbosity=2)
