"""The menu core's side of the Encore phone: COVER and CHARM turn over, are
kept in the settings file beside what is there already, and come back after a
restart, as does where PLACE put it; RESET ALL SETTINGS puts every one of them back; the HUD row is for the session, and only while the phone is on. Links the real nv2a_dk_menu.c, with
the rest of the game left out (what these rows never call is unresolved).
Requires GCC on PATH, on Linux. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import re
import shlex
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("phone_menu: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
# RESET ALL SETTINGS puts back every one of the phone's own keys.
menu = (root / "src/nv2a_dk/nv2a_dk_menu.c").read_text()
reset = menu[menu.index("static void reset_apply(void)"):]
reset = reset[:reset.index("\n}")]
for want in [f'cfg_set("{k}"' for k in sorted(set(re.findall(r'cfg_get\("(phone_[a-z_]+)"', menu)))] + [
        "dk_menu_phone_place_set(0, -1)", "dk_menu_phone_place_set(1, -1)", "dk_menu_phone_place_keep()"]:
    if want not in reset:
        raise SystemExit(f"phone_menu: RESET ALL SETTINGS lacks {want}")
with tempfile.TemporaryDirectory(prefix="phone_menu-") as d:
    exe, cfg = f"{d}/test.exe", pathlib.Path(d) / "settings.txt"
    subprocess.run(cc + ["-std=gnu11", "-O1", "-w", "-no-pie", "-DNV2A_DK_MENU", "-Isrc/nv2a_dk", "-Isrc", "-Iport",
                         "tests/phone_menu/test_main.c", "src/nv2a_dk/nv2a_dk_menu.c", "-o", exe, "-lpthread", "-lm",
                         "-Wl,--unresolved-symbols=ignore-all"], cwd=root, check=True)
    env = dict(os.environ, JSRF_SETTINGS_FILE=str(cfg))
    cfg.write_text("volume=3\n")
    subprocess.run([exe], env=env, cwd=d, check=True, timeout=30)
    with cfg.open("a") as f:
        f.write("phone=1\n")
    subprocess.run([exe, "again"], env=env, cwd=d, check=True, timeout=30)
    cfg.write_text("phone_cover=77\nphone_shell=9\nphone_charm=-3\nphone_home=7\nphone_place=2000\nphone_place_touch=-9\nshuffle_pool=9\n")
    subprocess.run([exe, "odd"], env=env, cwd=d, check=True, timeout=30)
