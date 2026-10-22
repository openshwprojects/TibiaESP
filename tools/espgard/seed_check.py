#!/usr/bin/env python3
"""Generate the Espgard world with other seeds and validate each one.

The shipped world uses one fixed seed, so a rule that only breaks on some
terrain would go unnoticed. This builds the world for each given seed into a
scratch dataset (data/espgard-seed<N>, map and layout only - objects,
monsters and NPCs come from data/espgard) and runs validate_world.py on it.

    python tools/espgard/seed_check.py 1 2 3

Run build_espgard.py first: the generator reads data/espgard's objects and
monster races. Exit status 1 if any seed fails.
"""
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def run_seed(seed):
    out = ROOT / "data" / ("espgard-seed%d" % seed)
    if out.exists():
        shutil.rmtree(out)
    (out / "dat").mkdir(parents=True)
    shutil.copy2(ROOT / "data" / "espgard" / "dat" / "objects.srv", out / "dat" / "objects.srv")
    code = (
        "import sys; sys.path.insert(0, %r)\n"
        "import gen_world as gw, world_v2 as w\n"
        "from pathlib import Path\n"
        "out = Path(%r)\n"
        "gw.MAP_DIR = out / 'map'; gw.DAT_DIR = out / 'dat'\n"
        "w.LAYOUT_PATH = out / 'layout.json'\n"
        "w.World(seed=%d).build()\n" % (str(HERE), str(out), seed))
    gen = subprocess.run([sys.executable, "-c", code], cwd=str(ROOT), capture_output=True, text=True)
    if gen.returncode != 0:
        return False, "generation failed:\n" + (gen.stdout + gen.stderr)[-2000:]
    val = subprocess.run([sys.executable, str(HERE / "validate_world.py"), "--dataset", out.name],
                         cwd=str(ROOT), capture_output=True, text=True)
    tail = "\n".join((val.stdout + val.stderr).strip().splitlines()[-4:])
    return val.returncode == 0, tail


def main():
    seeds = [int(a) for a in sys.argv[1:]] or [1, 2, 3]
    failed = 0
    for seed in seeds:
        ok, report = run_seed(seed)
        print("seed %d: %s" % (seed, "PASS" if ok else "FAIL"))
        for line in report.splitlines():
            print("    " + line)
        failed += not ok
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
