"""The idle-voice report queue (src/apu/apu_idle_reports.h) against a model
of the voice processor's walk, the front end's trap and DirectSound's
handler, and a check that src/apu/apu_vp.c is wired to it.

freeze: the 0.2.35 shape. An idle voice the title keeps (it persists) sits
ahead of a voice a thread is waiting on. Under the old rule (only the first
idle voice met on a frame is reported) the waiting voice is never reported
in 5000 frames; with the queue it is retired by frame 2, and the kept voice
goes on being reported once a frame. stereo: the same with a two-voice
client, whose first voice the title always lets go. latency: the handler
running only every 1 to 7 frames still retires the waiting voice within
two of its runs. dedupe: a front end that is never released holds each
idle voice once. stale: reports the title has overtaken (the voice is on
again, taken out of its list, or no longer found idle) are skipped.
counters: what the log line reports.

The voice processor itself (fe_method, the register file) is not built
here; the wiring check reads apu_vp.c instead. Requires GCC on PATH. CC,
when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "freeze": ["freeze, old rule: waiting voice cleared at frame -1",
               "freeze, queue: waiting voice cleared at frame 2"],
    "stereo": ["stereo, old rule: cleared at frame -1", "stereo, queue: cleared at frame 2"],
    "latency": ["latency 7 frames: queue cleared at frame 14, old rule -1"],
    "dedupe": ["dedupe: 1000 frames trapped, queue 6, reports 1"],
    "stale": ["stale: skipped as expected"],
    "counters": ["counters: delivered 2, held back 1 (voice 2, waited 0)"],
}

vp = (root / "src/apu/apu_vp.c").read_text(encoding="utf-8")
assert "fe_method(d, SE2FE_IDLE_VOICE, v);" in vp
assert vp.count("fe_method(d, SE2FE_IDLE_VOICE") == 1, \
    "idle reports must go out only through idle_report"
assert vp.count("apu_idle_reports_begin_walk(&d->vp.idle_reports);") == 2
assert vp.count("apu_idle_reports_found(&d->vp.idle_reports, v);") == 2
assert vp.count("idle_reports_deliver(d);") == 3, "frame, retire frame and drain"

with tempfile.TemporaryDirectory(prefix="apu_idle_reports-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=gnu11", "-Wall", "-Wextra", "-Isrc/apu",
                         "tests/apu_idle_reports/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")

print("apu_idle_reports: all cases passed")
