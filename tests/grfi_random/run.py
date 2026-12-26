"""Compile the pure RANDOM GRAFFITI Phase 1 header and run its checks.

port/grfi_random.h is self-contained on top of port/grfi_change.h
(the identity model and the shared pick-list enumeration) and
port/shuffle_seed.h (the game's own LCG and pick model), so the
test builds test_random.c alone against them. All fixtures are
synthetic. Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("grfi random: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="grfi-random-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
               "tests/grfi_random/test_random.c",
               "-o", exe]
    subprocess.run(command, cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=30)

# The wiring and the menu, checked as text (the grfi_change suite's
# pattern): Phase 1 lands through CHANGE GRAFFITI's shipped write
# path, its rows sit on the GRAFFITI page, and nothing about the
# phase claims the per-spot deal that is Phase 2.
manual = (root / "port" / "recomp_manual.c").read_text(encoding="utf-8")
feat = manual[manual.index("/* ---- CHANGE GRAFFITI (row 1080)"):]
feat = feat[:feat.index("/* The graffiti list's start functions")]
if '#include "grfi_random.h"' not in feat:
    raise SystemExit("wiring: the shuffle's pure half is not included")
if "grfi_random_plan(" not in feat:
    raise SystemExit("wiring: the area draw does not run the plan")
if "grfi_random_step(flow, now, scene_ok, in_play, &env);" not in feat:
    raise SystemExit("wiring: the shuffle is not stepped with the change")
for needle in ("grfi_slot_restore_guest(NULL, 0, 0, c, r->want[c].value);",
               "grfi_slot_setflag_guest(NULL, 0, 0, c, r->want[c].custom);",
               "shown = grfi_live_show(c);"):
    if needle not in feat:
        raise SystemExit("wiring: the shuffle's landing is not the shipped "
                         "write path: " + needle)

menu = (root / "src" / "nv2a_dk" / "nv2a_dk_menu.c").read_text(encoding="utf-8")
if '"RECOMP_GRFI_RANDOM", "grfi_random", 0, 0, 0' not in menu:
    raise SystemExit("menu: RANDOM GRAFFITI's switch is not the shipped-off pair")
row = menu[menu.index('CHECKA("RANDOM GRAFFITI"'):]
row = row[:row.index("),\n")]
if "different design" in row or "each graffiti spot" in row or \
        "two designs" in row:
    raise SystemExit("menu: the Phase 1 hint claims the per-spot deal")
if '"grfi_random_pool"' not in menu or '"UNLOCKED", "OWN", "BOTH"' not in menu:
    raise SystemExit("menu: the POOL row is missing or its choices moved")
if "switch_reset(&k_sw[SW_GRFI_RANDOM], 0);" not in menu:
    raise SystemExit("menu: RESET ALL does not put the shuffle back off")
print("wiring: the shuffle lands on the shipped write path, "
      "rows on the GRAFFITI page, no per-spot claim")
