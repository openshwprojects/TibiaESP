#!/usr/bin/env python3
"""Fast parallel incremental C/C++ builder for TibiaESP desktop server.

Preserves exact compiler flags (-std=c++98 -O2 -Wall -Wextra -pedantic -lws2_32)
from server/build.bat while caching object files in server/.obj/ and compiling
independent translation units in parallel across CPU cores.
"""

import concurrent.futures
import hashlib
import json
import os
import re
import subprocess
import sys
import time

SERVER_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_SRC_DIR = os.path.join(SERVER_DIR, "server")
OBJ_DIR = os.path.join(SERVER_SRC_DIR, ".obj")
MANIFEST_PATH = os.path.join(OBJ_DIR, "manifest.json")

SRCS = [
    "main.cpp",
    "miniz.c",
    "sha256.cpp",
    "perf.cpp",
    "save_queue.cpp",
    "accounts.cpp",
    "player_store.cpp",
    "houses.cpp",
    "http_server.cpp",
    "spells.cpp",
    "fluids.cpp",
    "combat_model.cpp",
    "monster_catalog.cpp",
    "npc_catalog.cpp",
    "login_protocol.cpp",
    "game_session.cpp",
    "inventory.cpp",
    "world_map.cpp",
    "frame.cpp",
    "netmsg.cpp",
    "net.cpp",
    "rsa.cpp",
    "bignum.cpp",
    "xtea.cpp",
]

FLAGS = ["-std=c++98", "-O2", "-Wall", "-Wextra", "-pedantic"]


def file_sha1(path):
    h = hashlib.sha1()
    with open(path, "rb") as fh:
        while True:
            chunk = fh.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def find_gxx():
    msys_bin = r"W:\TOOLS\msys64\ucrt64\bin"
    env = os.environ.copy()
    if os.path.isdir(msys_bin):
        env["PATH"] = msys_bin + os.pathsep + env.get("PATH", "")
        cand = os.path.join(msys_bin, "g++.exe")
        if os.path.isfile(cand):
            return cand, env
    return "g++", env


def compile_unit(gxx, env, src, obj_path):
    src_path = os.path.join(SERVER_SRC_DIR, src)
    cmd = [gxx] + FLAGS + ["-c", src_path, "-o", obj_path]
    res = subprocess.run(
        cmd, cwd=SERVER_SRC_DIR, env=env, capture_output=True, text=True, timeout=300
    )
    return src, res.returncode, res.stdout + res.stderr


INCLUDE_RE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.MULTILINE)


def compute_unit_dep_digests():
    local_files = {
        f for f in os.listdir(SERVER_SRC_DIR)
        if f.endswith((".c", ".cpp", ".h", ".inc"))
    }
    sha_map = {}
    direct_incs = {}
    for fname in local_files:
        fpath = os.path.join(SERVER_SRC_DIR, fname)
        sha_map[fname] = file_sha1(fpath)
        with open(fpath, "r", encoding="utf-8", errors="ignore") as fh:
            txt = fh.read()
        direct_incs[fname] = [
            m for m in INCLUDE_RE.findall(txt) if m in local_files
        ]

    unit_digests = {}
    for src in SRCS:
        seen = []
        visited = set()
        stack = [src]
        while stack:
            cur = stack.pop()
            if cur in visited:
                continue
            visited.add(cur)
            seen.append(cur)
            for dep in direct_incs.get(cur, ()):
                if dep not in visited:
                    stack.append(dep)
        seen.sort()
        h = hashlib.sha1()
        for f in seen:
            h.update(f.encode("utf-8"))
            h.update(b":")
            h.update(sha_map[f].encode("ascii"))
            h.update(b";")
        unit_digests[src] = h.hexdigest()
    return unit_digests


def main():
    clean = "--clean" in sys.argv
    os.makedirs(OBJ_DIR, exist_ok=True)
    gxx, env = find_gxx()

    unit_digests = compute_unit_dep_digests()

    manifest = {}
    if not clean and os.path.isfile(MANIFEST_PATH):
        try:
            with open(MANIFEST_PATH, "r", encoding="utf-8") as fh:
                manifest = json.load(fh)
        except Exception:
            manifest = {}

    if manifest.get("_flags") != FLAGS:
        manifest = {"_flags": FLAGS}

    to_compile = []
    obj_paths = []
    new_hashes = {}
    for src in SRCS:
        obj_path = os.path.join(OBJ_DIR, src + ".o")
        obj_paths.append(obj_path)
        sh = unit_digests[src]
        new_hashes[src] = sh
        if clean or not os.path.isfile(obj_path) or manifest.get(src) != sh:
            to_compile.append((src, obj_path))

    t0 = time.monotonic()
    if to_compile:
        workers = min(len(to_compile), max(2, os.cpu_count() or 4))
        with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
            futs = [pool.submit(compile_unit, gxx, env, s, o) for s, o in to_compile]
            for fut in concurrent.futures.as_completed(futs):
                src, rc, out = fut.result()
                if out.strip():
                    sys.stderr.write(out)
                if rc != 0:
                    print("BUILD FAILED on %s" % src, file=sys.stderr)
                    return rc
                manifest[src] = new_hashes[src]

    out_exe = os.path.join(SERVER_SRC_DIR, "tibiaesp.exe" if os.name == "nt" else "tibiaesp")
    link_cmd = [gxx] + FLAGS + ["-o", out_exe] + obj_paths
    if os.name == "nt":
        link_cmd.append("-lws2_32")
    lres = subprocess.run(
        link_cmd, cwd=SERVER_SRC_DIR, env=env, capture_output=True, text=True, timeout=60
    )
    if lres.stdout or lres.stderr:
        sys.stderr.write(lres.stdout + lres.stderr)
    if lres.returncode != 0:
        print("LINK FAILED", file=sys.stderr)
        return lres.returncode

    with open(MANIFEST_PATH, "w", encoding="utf-8") as fh:
        json.dump(manifest, fh, indent=2)

    dt = time.monotonic() - t0
    print("Built tibiaesp.exe (%d/%d units compiled in %.2fs)" % (len(to_compile), len(SRCS), dt))
    return 0


if __name__ == "__main__":
    sys.exit(main())
