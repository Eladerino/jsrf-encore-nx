"""The Android GRAPHICS page's RENDER SCALE and TEXTURE ANISOTROPY getters,
and the desktop GL menu's MSAA row, latch their settings-file value
(optimization pass 4, Sheet row 1172): read once, then kept, with a pick
updating both the file and the latch. Includes the real nv2a_dk_menu.c
(Android menu flavour) and checks nv2a_gl.c's MSAA wiring in its source.
Requires GCC on PATH, on Linux. CC, when set, is the compiler.
"""
import os
import pathlib
import re
import shlex
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("gfx_getters: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="gfx_getters-") as d:
    exe, cfg = f"{d}/test.exe", pathlib.Path(d) / "settings.txt"
    subprocess.run(cc + ["-std=gnu11", "-O1", "-w", "-no-pie", "-D_GNU_SOURCE", "-DNV2A_DK_MENU",
                         "-DXBOXRECOMP_ENCORE_MENU", "-Isrc/nv2a_dk", "-Isrc", "-Iport",
                         "tests/gfx_getters/test_main.c", "-o", exe, "-lpthread", "-lm",
                         "-Wl,--unresolved-symbols=ignore-all"], cwd=root, check=True)
    cfg.write_text("volume=3\nscale=3\naniso=4\n")
    env = dict(os.environ, JSRF_SETTINGS_FILE=str(cfg))
    env.pop("RECOMP_GL_ANISO", None)
    r = subprocess.run([exe], env=env, cwd=d, capture_output=True, text=True, timeout=30)
    print(r.stdout.strip())
    if r.returncode != 0:
        raise SystemExit(f"gfx_getters: exit {r.returncode}\n{r.stderr}")

# The GL side: menu_msaa_state reads the file only while its latch is
# unread, and sdl_pick_msaa writes the latch with the file.
gl = (root / "src/nv2a_gl/nv2a_gl.c").read_text(encoding="utf-8")
state = gl[gl.index("static int menu_msaa_state(void)"):]
state = state[:state.index("\n}\n")]
pick = gl[gl.index("static void sdl_pick_msaa(int n)"):]
pick = pick[:pick.index("\n}\n")]
if not re.search(r"if \(s_msaa_stored < 0\) s_msaa_stored = sdl_cfg_get\(\"msaa\", 0\);", state):
    raise SystemExit("gfx_getters: menu_msaa_state reads the file without its latch")
if state.count("sdl_cfg_get") != 1 or "s_msaa_stored = n > 1 ? n : 0;" not in pick:
    raise SystemExit("gfx_getters: the MSAA latch is not kept in step with a pick")
print("gfx_getters: the MSAA row latches; a pick updates it")
