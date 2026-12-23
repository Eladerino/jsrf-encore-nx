"""Compile and drive the achievements guest wiring (port/ach_probe.c
+ port/ach_runtime.c, included the way recomp_manual.c includes them)
over a fake guest space whose player pages are unmapped mid-test:
the row 1014 lifetime checks and row 1026's hardening of them. Also
pins the wiring at the source: stage_note must call
ach_player_invalidate(), mission_hook must open the load window the
flow step closes, the camera wrap must re-point through
ach_player_set, and the kernel free paths must call
ach_player_free_hook.

Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("ach_tick: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]

manual = (root / "port/recomp_manual.c").read_text()
start = manual.index("static void stage_note")
end = manual.index("void xbox_file_open_hook")
assert "ach_player_invalidate();" in manual[start:end], \
    "stage_note does not invalidate the player pointer on a stage load"

# Row 1026 check 1: the load window's three wiring points.
mi = manual.index("static void mission_hook")
assert mi < manual.index("ach_load_begin();", mi) \
    < manual.index("void sub_00030490"), \
    "mission_hook does not begin the achievements load window"
fi = manual.index("void sub_00051FC0(void)")
assert fi < manual.index("ach_load_step();", fi) \
    < manual.index("ach_runtime_tick();"), \
    "the flow step does not end the load window ahead of the tick"
assert "ach_player_set(who);" in manual, \
    "the camera wrap does not re-point through ach_player_set"
assert "s_player_va = who" not in manual, \
    "the camera wrap still stores the player pointer directly"

# Row 1026 check 2: the kernel free paths call the drop hook.
bridge = (root / "src/kernel/kernel_bridge.c").read_text()
assert "ach_player_free_hook(base, blk)" in bridge, \
    "NtFreeVirtualMemory's heap release does not call the free hook"
assert "ach_player_free_hook(addr," in bridge, \
    "MmFreeContiguousMemory does not call the free hook"
memory = (root / "src/kernel/kernel_memory.c").read_text()
xf = memory.index("xbox_NtFreeVirtualMemory(")
xf_end = memory.index("xbox_NtQueryVirtualMemory", xf)
assert memory[xf:xf_end].count("ach_player_free_hook(") >= 2, \
    "xbox_NtFreeVirtualMemory's decommit/release paths do not call the free hook"

with tempfile.TemporaryDirectory(prefix="ach_tick-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
               "tests/ach_tick/test_main.c", "-o", exe]
    subprocess.run(command, cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=30)
