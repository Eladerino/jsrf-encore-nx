"""The widescreen menus' side fill and strip (src/nv2a_gl/nv2a_gfx_gl.c) on a
real OpenGL context with no window: each side takes its own edge's colour,
the 4:3 picture between them is not touched, and the strip at the top left
takes the colour of the row under it.

Linux, with the EGL and GL headers (libegl-dev, libgl-dev); requires GCC on
PATH. Skipped where no context can be made.
"""
import pathlib
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("wide_fill: skipped, Linux only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="wide-fill-") as directory:
    exe = str(pathlib.Path(directory) / "test")
    subprocess.run(["gcc", "-O1", "-std=gnu11", "-no-pie", "-w", "-D_GNU_SOURCE",
                    "-DEGL_EGLEXT_PROTOTYPES", "-Isrc", "-Isrc/nv2a_gl", "-Isrc/kernel",
                    "tests/wide_fill/test_main.c", "src/nv2a_gl/nv2a_wide.c", "-o", exe,
                    "-Wl,--unresolved-symbols=ignore-all", "-lEGL", "-lGL", "-lm"],
                   cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
    print(run.stdout.strip())
    if run.returncode == 77:
        sys.exit(0)
    if run.returncode != 0:
        raise SystemExit(f"wide_fill: exit {run.returncode}\n{run.stderr}")
