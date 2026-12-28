"""The port's marker in the push buffer (ws_inject_tag, nv2a_gl_ws_tag),
through the real walk, executor and OpenGL renderer, with no surface, so no GL
call is made.

The title's thread queues a picture and returns; the walk draws it later. A
flag the queueing function raises and lowers is down by then; a marker queued
with the picture is not. Also: the marker never becomes a software method, a
real software method still does, and a flip drops a marker left open.

The HUD family's own tags (3 the VS lap count, 4 the race position, 5
the trick name; issue #82) ride the same walk the same way.

The widescreen menus marker (ws_inject_mark, nv2a_gl_ws_mark, the
0x574D0000 magic) rides the same walk: open, close, a lost close ending
at the flip, an unreadable code dropped, and a FILL mark arming the
frame's fill -- each seen by the draws made under it.

Linux, with the EGL and GL headers (libegl-dev, libgl-dev); requires GCC on
PATH.
"""
import pathlib
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("ws_tag: skipped, Linux only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="ws-tag-") as directory:
    tmp = pathlib.Path(directory)
    # do_draw returns at once with no surface: note the marker as it starts.
    source = (root / "src/nv2a_gl/nv2a_gl.c").read_text(encoding="utf-8")
    head = "static void do_draw(void)\n{\n"
    if source.count(head) != 1:
        raise SystemExit("ws_tag: nv2a_gl.c no longer defines do_draw as this test expects")
    source = source.replace(head, head + "    test_on_mark(g_menu_side, g_menu_piece, g_menu_fill);\n"
                                        "    test_on_draw(g_ws_tag);\n")
    (tmp / "nv2a_gl.c").write_text("#include <stdint.h>\nvoid test_on_draw(uint32_t);\n"
                                   "void test_on_mark(int, unsigned, int);\n" + source,
                                   encoding="utf-8")
    exe = str(tmp / "test")
    subprocess.run(["gcc", "-O1", "-std=gnu11",
                    "-Werror=implicit-function-declaration", "-no-pie", "-D_GNU_SOURCE",
                    "-Isrc", "-Isrc/nv2a_gl", "-Isrc/kernel", "-Isrc/d3d", "-Itemplates/runtime",
                    "tests/ws_tag/test_main.c", str(tmp / "nv2a_gl.c"),
                    "src/kernel/nv2a_pb_scan.c", "src/kernel/nv2a_pb_exec.c",
                    "src/nv2a_gl/nv2a_wide.c", "src/platform/encore_env.c", "-o", exe,
                    "-Wl,--unresolved-symbols=ignore-all", "-lm"], cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=30,
                         env={"RECOMP_GL": "1", "RECOMP_PB_EXEC": "1", "RECOMP_FPS": "0"})
    print(run.stdout.strip())
    if run.returncode != 0:
        raise SystemExit(f"ws_tag: exit {run.returncode}\n{run.stderr}")
