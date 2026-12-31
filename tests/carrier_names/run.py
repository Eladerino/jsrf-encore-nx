"""Compile the real path, mods and file layers with the now-playing
watch (port/npw_watch.h) and play the guest's side of a start: the
stream open through xbox_NtCreateFile, then the sound manager's
current id settling. What must hold is in test_main.c.
Requires GCC on PATH. POSIX hosts only. Windows has its own file backend:
where MinGW-w64 and Wine are both on PATH, the same checks run on that too,
and otherwise it says it did not.
"""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("carrier names: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="carrier-names-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Iport", "-Isrc", "-Isrc/platform",
               "tests/carrier_names/test_main.c",
               "src/kernel/kernel_path.c", "src/kernel/kernel_mods.c",
               "src/kernel/kernel_file.c", "src/platform/win32_compat.c",
               "src/platform/encore_env.c",
               "-o", exe, "-lm", "-lpthread"]
    subprocess.run(command, cwd=root, check=True)
    (work / "tree").mkdir()
    subprocess.run([exe, str(work / "tree")], check=True, timeout=30)
    mingw, wine = shutil.which("x86_64-w64-mingw32-gcc"), shutil.which("wine64") or shutil.which("wine")
    if not mingw or not wine:
        print("carrier names: the Windows backend was not checked (needs MinGW-w64 and Wine)")
        sys.exit(0)
    subprocess.run([mingw, "-std=gnu11", "-w", "-static", *command[3:5], "tests/carrier_names/test_main.c",
                    "src/kernel/kernel_path.c", "src/kernel/kernel_mods.c", "src/kernel/kernel_file.c",
                    "src/platform/encore_env.c",
                    "-o", str(work / "win.exe"), "-lpthread"], cwd=root, check=True)
    (work / "wtree").mkdir()
    env = {"PATH": os.environ["PATH"], "HOME": str(work), "LANG": "C.UTF-8", "WINEPREFIX": str(work / "wine"),
           "WINEDEBUG": "-all", "WINEDLLOVERRIDES": "mscoree,mshtml="}
    subprocess.run([wine, str(work / "win.exe"), "wtree"], cwd=work, env=env, check=True, timeout=120)
    subprocess.run(["wineserver", "-k"], env=env, check=False)
