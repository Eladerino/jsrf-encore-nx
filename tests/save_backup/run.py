"""Compile the Switch save-backup block and drive it without a console.

Takes the save_backup block from port/switch/jsrf_switch.c, verbatim
(it calls no libnx), and checks copy fidelity, the unchanged skip,
rotation across simulated boots, and the failure path against
synthetic title folders. Requires GCC on PATH.
"""
import pathlib
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
src = (root / "port/switch/jsrf_switch.c").read_text(encoding="utf-8")
start = src.index("/* ---- save_backup ---- */")
end = src.index("/* ---- end save_backup ---- */")
source = ("#include <stdint.h>\n#include <stdio.h>\n#include <stdlib.h>\n"
          "#include <string.h>\n#include <dirent.h>\n#include <unistd.h>\n"
          "#include <sys/stat.h>\n#include <sys/types.h>\n"
          + src[start:end]
          + (root / "tests/save_backup/test_main.c").read_text(encoding="utf-8"))

with tempfile.TemporaryDirectory(prefix="save_backup-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-Wno-error=format-truncation", "-x", "c", "-", "-o", exe],
                   cwd=root, input=source, text=True, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    print(run.stdout + run.stderr, end="")
    sys.exit(run.returncode)
