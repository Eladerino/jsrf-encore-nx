"""Compile the pure CHANGE GRAFFITI header and run its checks.

port/grfi_change.h is self-contained on top of
port/graffiti_import.h (the identity model, the list building,
the gate table, the request's time box), so the test builds
test_change.c alone against them. All fixtures are synthetic.
Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("grfi change: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="grfi-change-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
               "tests/grfi_change/test_change.c",
               "-o", exe]
    subprocess.run(command, cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=30)

# Review 4, the port's wiring (recomp_manual.c):
src = (root / "port" / "recomp_manual.c").read_text(encoding="utf-8")
feat = src[src.index("/* ---- CHANGE GRAFFITI (row 1080)"):]
feat = feat[:feat.index("/* The graffiti list's start functions")]
# 1. The landing writes the cell, then the live sheet itself, and starts no
#    object 7 action mid-play (action 25 mallocs 2 MB unchecked; the stock
#    callers run it behind the loading screen).
if "sub_000256A0, 0x000256A0u" in feat or "grfi_obj7_start" in feat:
    raise SystemExit("wiring: CHANGE GRAFFITI starts an object 7 action mid-play")
if "grfi_slot_restore_guest(NULL, 0, 0, r->cls, r->pick.value);" not in feat \
        or "grfi_slot_setflag_guest(NULL, 0, 0, r->cls, r->pick.custom);" not in feat:
    raise SystemExit("wiring: the landing no longer writes the player's cell")
if not (feat.index("grfi_slot_setflag_guest(NULL, 0, 0, r->cls") < feat.index("shown = grfi_live_show(r->cls);")
        < feat.index("grfi_live_keep();")):
    raise SystemExit("wiring: the landing is not cell, live sheet, cache drive, in that order")
# 2. The menu thread hands a pick over in one atomic word; only the flow
#    thread arms the request.
req = feat[feat.index("void recomp_grfi_change_request(int cls, int idx)\n{"):]
req = req[:req.index("\n}\n")]
if "s_grfi_change_req" in req or "__atomic_store_n(&s_grfi_change_post" not in req:
    raise SystemExit("wiring: the menu thread touches the request directly")
step = feat[feat.index("static void grfi_change_step("):]
if "__atomic_exchange_n(&s_grfi_change_post, 0u" not in step:
    raise SystemExit("wiring: the flow step does not take the menu's pick")
# 3. The menu reads its own copy of the snapshot, taken under the
#    sequence lock; the publish bumps the sequence around the copy.
menu = feat[feat.index("int recomp_grfi_change_ready(void);"):feat.index("/* ---- the request and its step")]
if "s_grfi_change_snap" in menu:
    raise SystemExit("wiring: a menu getter reads the flow thread's snapshot")
if feat.count("__atomic_fetch_add(&s_grfi_change_seq, 1") != 2:
    raise SystemExit("wiring: the snapshot publish is not inside the sequence lock")
print("wiring: cell and live sheet landing, one-word handoff, menu copy under the sequence lock")
