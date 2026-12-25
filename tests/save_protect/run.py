"""Compile and drive the pure decision table of item 17's save
protection (port/save_protect.h): which host paths, arm states and
call kinds divert the story save to its side file, keep its delete
back, read the side file, or pass untouched.

The file-layer run the plan sketches (playing the game's delete /
create / write / close sequence through the real kernel layer) is
not in this suite: the kernel file layer has no host harness in this
tree (tests/menu_pick_notify's style needs the whole path, mods and
handle layers linked), so what is proven here is the classification
itself and the divert's content behaviour -- the seed copy and the
no-truncate open, driven on real files with the exact flags the
kernel uses -- plus the kernel translation unit's compile in the
build. The full sequence behaviour is the hardware check's, with a
save copy kept on the PC.

Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("save_protect: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="save_protect-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
               "tests/save_protect/test_main.c", "-o", exe]
    subprocess.run(command, cwd=root, check=True)
    run = subprocess.run([exe], cwd=root, capture_output=True, text=True,
                         timeout=30)
    print(run.stdout, end="")
    if run.returncode != 0:
        print(run.stderr, file=sys.stderr)
        raise SystemExit(f"save_protect: exit {run.returncode}")
print("save_protect: suite pass")
