"""The widescreen menus marks through the real deko3d executor
(src/kernel/nv2a_pb_exec_dk.c), walked by the real pushbuffer scan, with
a recording back end in place of the renderer.

A plain menu sends its FILL and then its STRIP with no draw between;
the executor used to keep only the last mark in one field, so the FILL
was lost and every such menu went unfilled on the Switch. The marks now
ride three batch fields (ws_mark, ws_menu_fill, ws_menu_strip), and
this test drives the stream the game side sends: FILL then STRIP then
a draw; a part's close followed at once by a FILL; and a flip dropping
all three.

The producer tag (ws_inject_tag, the 0x57534200 magic) rides the same
executor on the batch's ws_tag field: the HUD family's tags (issue
#82) open, reach their draw, close, and are dropped by a flip.

Linux, GCC on PATH. The include order puts src/kernel ahead of
src/nv2a_gl: both hold an nv2a_backend.h, and the batch this test
reads is the kernel one's.
"""
import pathlib
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("ws_mark_dk: skipped, Linux only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="ws-mark-dk-") as directory:
    exe = str(pathlib.Path(directory) / "test")
    subprocess.run(["gcc", "-O1", "-std=gnu11",
                    "-Werror=implicit-function-declaration", "-no-pie", "-D_GNU_SOURCE",
                    "-Isrc", "-Isrc/kernel", "-Isrc/nv2a_gl", "-Isrc/d3d", "-Itemplates/runtime",
                    "tests/ws_mark_dk/test_main.c",
                    "src/kernel/nv2a_pb_scan.c", "src/kernel/nv2a_pb_exec_dk.c",
                    "src/nv2a_gl/nv2a_wide.c", "src/platform/encore_env.c", "-o", exe,
                    "-Wl,--unresolved-symbols=ignore-all", "-lm"], cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=30,
                         env={"RECOMP_PB_EXEC": "1", "RECOMP_FPS": "0"})
    print(run.stdout.strip())
    if run.returncode != 0:
        raise SystemExit(f"ws_mark_dk: exit {run.returncode}\n{run.stderr}")
