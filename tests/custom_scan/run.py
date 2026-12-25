"""Extract the menu's custom-track scan (the CUSTOMSCAN span of
src/nv2a_dk/nv2a_dk_menu.c), compile it over the same storage and run
it on a made-up folder: which files are listed, by what name, and in
what order. Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("custom scan: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
menu = (root / "src/nv2a_dk/nv2a_dk_menu.c").read_text(encoding="utf-8")
span = menu[menu.index("/* CUSTOMSCAN-BEGIN"):menu.index("/* CUSTOMSCAN-END */")]
with tempfile.TemporaryDirectory(prefix="custom-scan-") as directory:
    work = pathlib.Path(directory)
    (work / "customscan.inc").write_text(span, encoding="utf-8")
    (work / "tracks").mkdir()
    exe = str(work / "test.exe")
    subprocess.run(["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Isrc", "-Isrc/platform",
                    "-I" + str(work), "tests/custom_scan/test_main.c", "-o", exe],
                   cwd=root, check=True)
    subprocess.run([exe, str(work / "tracks")], check=True, timeout=30)
