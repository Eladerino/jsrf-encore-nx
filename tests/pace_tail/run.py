"""The two orders of a flip -- wait then draw the window, or draw it and then
wait (RECOMP_PACE_TAIL) -- and the account that compares them.

  meter    src/nv2a_gl/nv2a_pace_meter.h with frames made up here
  egl      src/nv2a_gl/nv2a_pace_egl.c against an EGL of the test's own: the
           extension missing, refused, on another clock, a window that is
           replaced, a frame that is never shown
  show     src/nv2a_gl/nv2a_pace_show.h, the refresh each frame is for
           (RECOMP_PACE_SHOW), with frames made up here
  flips    cut from src/nv2a_gl/nv2a_gl.c, verbatim: frame_pace, the window's
           drawing and the swap, on a clock, a GPU and a display that are
           simulated. Each order has to call things in its own order and wait
           once a flip, whatever there is to draw; the frame rate has to be
           the same; and on displays of 59.94 to 240 Hz, the new one's frames
           have to be ready when they are due. Then a city, where the GPU
           finishes frames on either side of a refresh, with and without a
           refresh asked for.

The simulated phone starts a frame's GPU work at the first flush or swap and
shows the newest finished picture at each refresh. It shows that the change
does what it says it does. How much it does on a real phone, only the same
account on that phone can say (pace_tail=ab in options.txt).
Requires GCC on PATH.
"""
import pathlib
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
here = root / "tests/pace_tail"
gl = (root / "src/nv2a_gl/nv2a_gl.c").read_text(encoding="utf-8")


def cut(start, end, after=0):
    at = gl.index(start, after)
    return gl[at:gl.index(end, at)]


flips = (cut("static struct {\n    uint64_t frames, late, restarts", "/* Sleep for ts")
         + "#define pace_sleep(ts) sim_nanosleep((ts), NULL)\n"
         + cut("static double g_fps_period = -1.0;", "#if defined(XBOXRECOMP_ENCORE_MENU)")
         + cut("static double g_pace_due;", "/* The device on a thread of its own (RECOMP_GL_THREAD=1")
         + cut("static void frame_pace(void)\n{", "/* A frame with little in it"))
present = cut("    /* Now, or once the window is drawn (RECOMP_PACE_TAIL). */",
              "    /* Anti-aliasing turned on, off or changed since the last flip")

with tempfile.TemporaryDirectory(prefix="pace_tail-") as directory:
    directory = pathlib.Path(directory)
    (directory / "cut_flips.h").write_text(flips, encoding="utf-8")
    (directory / "cut_present.h").write_text(present, encoding="utf-8")
    (directory / "EGL").mkdir()
    (directory / "EGL/egl.h").write_text((here / "fake_egl.h").read_text(encoding="utf-8"), encoding="utf-8")
    inc = [f"-I{directory}", f"-I{root / 'src/nv2a_gl'}"]
    for name, sources in (("meter", []), ("show", []), ("egl", [root / "src/nv2a_gl/nv2a_pace_egl.c"]), ("flips", [])):
        exe = str(directory / name)
        subprocess.run(["gcc", "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-function", "-DPACE_EGL_TEST=1", *inc,
                        str(here / f"test_{name}.c"), *map(str, sources), "-o", exe, "-lm"], check=True)
        run = subprocess.run([exe], timeout=120)
        if run.returncode:
            sys.exit(f"pace_tail: {name} FAILED")

# Android starts with both on, and its menu's row and reset know it.
android = (root / "port/android/jsrf_android.c").read_text(encoding="utf-8")
env = android[android.index("k_env[][2] = {"):android.index("};", android.index("k_env[][2] = {"))]
menu = (root / "src/nv2a_dk/nv2a_dk_menu.c").read_text(encoding="utf-8")
for what, ok in (("on at the start", all(f'{{ "{v}", "1" }}' in env for v in ("RECOMP_PACE_TAIL", "RECOMP_PACE_SHOW"))),
                 ("options.txt wins", '{ "pace_tail",       "RECOMP_PACE_TAIL",       0 }' in android),
                 ("RESET ALL SETTINGS puts it on", "even_set(0, 1);" in menu[menu.index("static void reset_apply(void)"):])):
    print(f"  {'ok  ' if ok else 'FAIL'} android: {what}")
    if not ok:
        sys.exit("pace_tail: android FAILED")
print("pace_tail: all passed")
