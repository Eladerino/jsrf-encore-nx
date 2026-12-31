"""The Windows launcher's settings writer (Sheet rows 1981 and 2011): cfg_get
and cfg_set of launcher/windows/jsrf_launcher.c, cut as they stand and built
here over a few stand-ins for the Windows calls. A long line stays one line,
and a copy that did not all reach the disk never replaces the settings.
Requires GCC on PATH, on Linux.
"""
import pathlib
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("launcher_cfg: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]
src = (root / "launcher/windows/jsrf_launcher.c").read_text(encoding="utf-8")
cut = src[src.index("static int cfg_get("):src.index("static int find_image_in(")]
with tempfile.TemporaryDirectory(prefix="launcher_cfg-") as d:
    (pathlib.Path(d) / "cfg.inc").write_text(cut, encoding="utf-8")
    subprocess.run(["gcc", "-std=gnu11", "-O1", "-g", "-Wall", "-fsanitize=address,undefined", f"-I{d}",
                    "tests/launcher_cfg/test_main.c", "-o", f"{d}/test", "-Wl,--wrap=fclose"], cwd=root, check=True)
    subprocess.run([f"{d}/test"], cwd=d, check=True, timeout=30)
