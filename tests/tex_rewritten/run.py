"""A texture the port changes in place reaches the picture, without the game.

Takes the GL renderer's own sample of a texture and its dropping of the ones
it is told about, out of src/nv2a_gl/nv2a_gl.c as they stand, with the word
between the two threads (src/kernel/nv2a_rewritten.c). Shows that a graffiti
design with clear edges put into its sheet is one the sample can't see, that
the word drops that texture and no other, and that no word is lost between
two threads. Then reads that both renderers take the words once a frame.
Requires GCC on PATH. CC, when set, is the compiler instead.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
gl = (root / "src/nv2a_gl/nv2a_gl.c").read_text(encoding="utf-8")
dk = (root / "src/kernel/nv2a_pb_exec_dk.c").read_text(encoding="utf-8")


def cut(name):
    i = gl.index(name)
    return gl[i:gl.index("\n}\n", i) + 3]


parts = [cut("static uint32_t tex_bytes("), cut("static uint32_t tex_sample("), cut("static void tcache_drop("), cut("static void tcache_rewritten(")]
cc = shlex.split(os.environ.get("CC", "gcc"))
kinds = [[]] if os.name == "nt" else [["-fsanitize=address,undefined", "-fno-sanitize-recover=all"], ["-fsanitize=thread"]]
with tempfile.TemporaryDirectory(prefix="tex_rewritten-") as d:
    (pathlib.Path(d) / "parts.inc").write_text("\n".join(parts), encoding="utf-8")
    exe = str(pathlib.Path(d) / "test.exe")
    for san in kinds:
        subprocess.run(cc + ["-std=gnu11", "-O1", "-g", "-w", *san, "-Isrc/kernel", "-Iport", "-Isrc/nv2a_dk", f"-I{d}", "tests/tex_rewritten/test_main.c",
                             "src/kernel/nv2a_rewritten.c", "src/nv2a_dk/dk_phone_tag.c", "-o", exe, "-lpthread", "-lm"], cwd=root, check=True)
        subprocess.run([exe], check=True, timeout=60)

# Once a frame in the GL renderer, before the slow comparison takes its turn;
# in the deko3d executor before the flip, so the next frame's draws see it.
if "tcache_sweep(); tcache_rewritten(); tcache_verify();" not in gl:
    raise SystemExit("wiring: the GL renderer doesn't take the words at the end of a frame")
stall = dk[dk.index("    case NV097_FLIP_STALL:"):]
if not 0 < stall.index("while (nv2a_rewritten_take(&va, &bytes))") < stall.index("s_backend->written(va, bytes);") < stall.index("s_backend->flip();"):
    raise SystemExit("wiring: the deko3d executor doesn't pass the words on before a flip")
print("tex_rewritten: both renderers take the words once a frame")
