"""Compile and drive the achievements guest wiring (port/ach_probe.c
+ port/ach_runtime.c, included the way recomp_manual.c includes them)
over a fake guest space whose player pages are unmapped mid-test:
the row 1014 lifetime checks and their row 1039 rework -- the load
window that closes only when a new player is seen, the free hook
watching the whole player object, and the page-readable bitmap the
protect / decommit / commit paths feed. Also pins the wiring at the
source: stage_note must call ach_player_invalidate(), mission_hook
must open the load window (and the flow step may close it only
once the game is back in play after the load), the
camera wrap must re-point through ach_player_set, the kernel free
paths must call ach_player_free_hook, and the memory paths must
feed the bitmap.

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
runtime = (root / "port/ach_runtime.c").read_text()
# Row 1039 took out a flow step that closed the window at the very next
# frame. Review 3's real end closes it in the flow step only once the
# game has left play for the load and come back (or after a grace in
# play), so the old one-frame close must not return.
assert "ach_load_step" not in manual and "ach_load_step" not in runtime, \
    "the old one-frame flow-step close is back"
fs = runtime[runtime.index("void ach_load_flow_step"):]
fs = fs[:fs.index("\n}\n")]
assert "s_ach_left_play" in fs and "ACH_LOAD_PLAY_GRACE_S" in fs, \
    "the load window's flow-step end does not wait for the return to play"
assert "ach_load_flow_step(flow_state, now);" in manual, \
    "the flow step does not feed the load window its state"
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

# Row 1039 (c): the bitmap exists in the layout header, the protect
# path feeds it and drops the pointer, the decommit / commit paths
# feed it, the heap release and the MEM_COMMIT-only recommit feed it
# in the bridge, and the readers check readability, not just span.
layout_h = (root / "src/kernel/xbox_memory_layout.h").read_text()
assert "xbox_guest_readable" in layout_h \
    and "xbox_guest_pages_mark" in layout_h, \
    "the page-readable bitmap is missing from the layout header"
mp = memory.index("xbox_MmSetAddressProtect(PVOID")
mp_body = memory[mp:memory.index("\n}", mp)]
assert "xbox_guest_pages_mark" in mp_body \
    and "ach_player_free_hook" in mp_body, \
    "MmSetAddressProtect does not feed the bitmap / drop the pointer"
assert memory.count("xbox_guest_pages_mark") >= 5, \
    "a bitmap feed went missing from kernel_memory.c"
assert bridge.count("xbox_guest_pages_mark") >= 2, \
    "a bitmap feed went missing from kernel_bridge.c"
probe = (root / "port/ach_probe.c").read_text()
assert probe.count("xbox_guest_readable") >= 3, \
    "a probe reader fell back to the span check alone"
assert "xbox_guest_readable" in runtime, \
    "ach_runtime.c does not check readability"
hook = runtime.index("ach_player_free_hook(uint32_t base")
assert "ACHP_PLAYER_SPAN" in runtime[hook:hook + 4000], \
    "the free hook does not watch the whole player span"

with tempfile.TemporaryDirectory(prefix="ach_tick-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
               "-Isrc", "-Isrc/platform", "-Isrc/kernel",
               "tests/ach_tick/test_main.c", "src/platform/encore_env.c", "-o", exe]
    subprocess.run(command, cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=30)
