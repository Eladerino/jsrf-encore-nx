"""The 3D voice census and the HRTF mix fix, on the real code, without audio.

Cuts the 3D voice block of src/apu/apu_vp.c (s3d_census_due,
s3d_mix_channel, s3d_census) and the HRTF filter of src/apu/apu_state.h
verbatim, and builds them with tests/apu_3d/test_main.c. The test checks
when the census prints, which channel each bin slot mixes from, that a mono
3D voice filtered to the right ear reaches the right-hand HRTF submix (and
that upstream's pick lost it), and the census lines on stderr. The voice
processor around them (decoding, envelopes, the PIO methods that count
SET_HRIR writes) is not built here. Requires GCC on PATH.
"""
import pathlib
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
vp = (root / "src/apu/apu_vp.c").read_text(encoding="utf-8")
state = (root / "src/apu/apu_state.h").read_text(encoding="utf-8")


def cut(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]


census = cut(vp, "/* ---- 3D voices: a census, and HRTF as an opt-in",
             "/* ============================================================\n"
             " * Voice register accessors")
hrtf = cut(state, "#define HRTF_SAMPLES_PER_FRAME",
           "/* ============================================================\n"
           " * ADPCM Decoder")
regs = [line for line in (root / "src/apu/apu_regs.h").read_text(encoding="utf-8").splitlines()
        if line.startswith(("#define MCPX_HW_MAX_3D_VOICES", "#define NUM_SAMPLES_PER_FRAME",
                            "#define HRTF_NULL_HANDLE"))]
assert len(regs) == 3, regs

prelude = """
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* apu_shim.h's g_config, as far as the cut reads it. */
static struct { struct { float volume_limit; bool hrtf; } audio; } g_config;
"""

with tempfile.TemporaryDirectory(prefix="apu_3d-") as directory:
    src = pathlib.Path(directory) / "apu_3d_cut.c"
    src.write_text(prelude + "\n".join(regs) + "\n" + hrtf + census
                   + (root / "tests/apu_3d/test_main.c").read_text(encoding="utf-8"),
                   encoding="utf-8")
    exe = str(pathlib.Path(directory) / "test")
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wno-unused-function",
                    str(src), "-o", exe, "-lm"], check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    print(run.stdout, end="")
    lines = [l for l in run.stderr.splitlines() if l.startswith("  [3D]")]
    voice = [l for l in lines if l.startswith("  [3D] voice")]
    counts = [l for l in lines if "SET_HRIR writes" in l]
    ok = run.returncode == 0
    checks = [
        (len(voice) == 3, "the census printed three voice lines (first, change, other voice)"),
        (any("voice  5 hrtf 12" in l and "-10.0dB" in l and "off" in l for l in voice),
         "a voice line gives its handle, its volumes in dB and 'off' for a silent one"),
        (any("hrtf none" in l for l in voice), "a voice with no HRTF target says none"),
        (len(counts) == 2 and "SET_HRIR writes 7" in counts[-1],
         "the counts line came once a second, with the SET_HRIR count"),
    ]
    for good, what in checks:
        print(("  ok   " if good else "  FAIL ") + what)
        ok &= good
    if not ok:
        print(run.stderr)
    print("apu_3d: " + ("all passed" if ok else "FAILED"))
    sys.exit(0 if ok else 1)
