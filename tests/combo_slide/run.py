"""SHUFFLE: COMBO (port/combo_slide.h and its hooks in
port/recomp_manual.c): the hooks as they are, over a made-up guest memory,
with stand-ins for the game's landing, combo end, jump, boost button and
skating step, called in the order the game calls them in an update. Sweeps
the tap from twelve updates before the ground to twelve after, which the
first try at this (Dec 26, 2026) would have failed: it kept a combo for a
tap in one update only. Then half a million updates of random play, holding
the rules a freeze or a lost combo would break: one call into the game and no
other, at most one combo end a combo, the pad's word, the stack and the
registers put back, nothing held back with no slide to show for it.
No game code or generated code is needed.
Requires GCC on PATH, on Linux. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("combo_slide: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]

# Pinned at the source: the one guest call COMBO makes is the combo's end,
# and it waits on nothing.
manual = (root / "port/recomp_manual.c").read_text()
part = manual[manual.index("/* ---- SHUFFLE: COMBO ----"):manual.index("static void skate_step(void);")]
code = re.sub(r"/\*.*?\*/", "", part, flags=re.S)
assert re.findall(r"guest_call_cdecl\((\w+)", code) == ["sub_0009C350_gen"]
for bad in ("recomp_lookup", "air_sound_call", "while", "pthread", "Sleep", "EnterCritical", "sub_0009BB10", "sub_0009BB30"):
    assert bad not in code, f"combo_slide: {bad} in the COMBO hooks"

cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="combo-slide-") as d:
    gen = pathlib.Path(d) / "recomp" / "gen"
    gen.mkdir(parents=True)
    shutil.copy(root / "templates/runtime/recomp_types.h", gen)
    exe = f"{d}/test"
    inc = ["-I" + d] + ["-I" + p for p in (
        "port", "src", "src/nv2a_dk", "src/nv2a_gl", "src/kernel", "src/input",
        "src/platform", "src/audio", "templates/runtime")]
    subprocess.run(cc + ["-std=gnu11", "-O1", "-w", "-no-pie", *inc,
                         "tests/combo_slide/test_main.c", "tests/combo_slide/prefs.c", "-o", exe,
                         "-lpthread", "-lm", "-Wl,--unresolved-symbols=ignore-all"],
                   cwd=root, check=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("RECOMP_", "JSRF_"))}
    subprocess.run([exe], env=env, cwd=d, check=True, timeout=120)
