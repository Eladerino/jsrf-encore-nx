"""Compile the pure RANDOM GRAFFITI Phase 2 header and run its checks.

port/grfi_spots.h is self-contained on top of port/grfi_change.h
(the identity model), so the test builds test_spots.c alone
against them. All fixtures are synthetic -- the kept file's cases
included: a dummy save in a dummy folder, written and read back
through the same byte format the game build uses, then the
corrupt, truncated and wrong-fingerprint cases. That is the
lane's dummy-data gate for save-adjacent writes, and it runs
here, on the host, before any device build carries the feature.
Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("grfi spots: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="grfi-spots-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
               "tests/grfi_spots/test_spots.c",
               "-o", exe]
    subprocess.run(command, cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=30)

# The wiring and the menu, checked as text (the lane's pattern):
# the capture rides the spot update's catch, the substitution the
# mesh draw's, the step runs with CHANGE GRAFFITI's, the extra
# sheets register through the texture manager's own function
# under Encore's own ids, and the KEEP TAGS row is on the GRAFFITI
# page with RESET ALL restoring its default.
manual = (root / "port" / "recomp_manual.c").read_text(encoding="utf-8")
for needle in ('#include "grfi_spots.h"',
               "grfi_spots_step(flow, now, scene_ok, in_play, &env);",
               "grfi_spots_capture(spot, spots_de, spots_was, now);",
               "grfi_spots_patch(mesh);",
               "guest_call_cdecl(sub_0006E1C0, 0x0006E1C0u, 1, a)",
               "0x52470002u", "0x52470003u"):
    if needle not in manual:
        raise SystemExit("wiring: missing " + needle)

# The arming gate itself, as text: KEEP TAGS alone. The vc255
# diagnosis proved the shipped coupling to RANDOM GRAFFITI was the
# break, so the gate's body must name the keep key and must not
# name the shuffle's, and the row's hint must not claim the need.
gate_at = manual.find("static int grfi_spots_on(void)")
gate = manual[gate_at:manual.find("}", gate_at)] if gate_at >= 0 else ""
if '"RECOMP_GRFI_KEEP_TAGS"' not in gate:
    raise SystemExit("gate: grfi_spots_on does not read KEEP TAGS")
if "GRFI_RANDOM" in gate or "grfi_random" in gate:
    raise SystemExit("gate: grfi_spots_on is coupled to RANDOM GRAFFITI again")
if "[SPOTS] t=%.1f armed on KEEP TAGS alone" not in manual:
    raise SystemExit("gate: the unconditional arming log line is missing")
if "[SPOTS] t=%.1f first tag kept" not in manual:
    raise SystemExit("gate: the unconditional first-kept log line is missing")

menu = (root / "src" / "nv2a_dk" / "nv2a_dk_menu.c").read_text(encoding="utf-8")
if "Needs RANDOM GRAFFITI on" in menu:
    raise SystemExit("menu: the KEEP TAGS hint still claims it needs RANDOM")
if '"RECOMP_GRFI_KEEP_TAGS", "grfi_keep_tags", 1, 0, 0' not in menu:
    raise SystemExit("menu: KEEP TAGS' switch is not the default-on pair")
if 'CHECKA("KEEP TAGS"' not in menu:
    raise SystemExit("menu: the KEEP TAGS row is missing")
if "switch_reset(&k_sw[SW_GRFI_KEEP_TAGS], 1);" not in menu:
    raise SystemExit("menu: RESET ALL does not put KEEP TAGS back on")
print("wiring: capture, draw substitution, manager registration "
      "and the KEEP TAGS row are in place")
