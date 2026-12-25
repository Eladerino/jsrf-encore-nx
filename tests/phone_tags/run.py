"""The phone's graffiti pictures without the game: made-up canvases, in files
and saves laid out as the game's. Checked: the small pictures against the
importer's own decoder, a plain average of it; which file and which place in
it a design is read from; short, missing and mislabelled files; the last few
kept and the oldest let go; and the reading on its own thread, all under the
address, undefined-behaviour and thread checks. Requires GCC on PATH. CC,
when set, is the compiler instead.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
kinds = [[]] if os.name == "nt" else [["-fsanitize=address,undefined", "-fno-sanitize-recover=all"], ["-fsanitize=thread"]]
with tempfile.TemporaryDirectory(prefix="phone_tags-") as d:
    for i, san in enumerate(kinds):
        exe = str(pathlib.Path(d) / f"test{i}.exe")
        subprocess.run(cc + ["-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Wno-unused-function", *san, "-Iport", "-Isrc/nv2a_dk",
                             "port/phone_tags.c", "src/nv2a_dk/dk_phone_tag.c", "tests/phone_tags/test_main.c", "-o", exe, "-lm", "-lpthread"],
                       cwd=root, check=True)
        run = subprocess.run([exe], capture_output=True, text=True, timeout=240,
                             env=dict(os.environ, TSAN_OPTIONS="report_thread_leaks=0"))
        if run.returncode:
            raise SystemExit(f"{san}: exit {run.returncode}\n{run.stdout}{run.stderr[-4000:]}")
        print(run.stdout.strip(), " ".join(san))
