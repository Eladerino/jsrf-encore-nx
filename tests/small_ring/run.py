"""Small draws by the ring (RECOMP_GL_SMALL_RING) and the account of what a
frame's draws cost (draw_cost.h).

test_cost.c: the account alone. test_gl.c: nv2a_gfx_gl.c as the engine builds
it, on a headless EGL context, for OpenGL 3.3 core and for OpenGL ES: the same
260 frames drawn the old way, by the ring and each in turn must come out the
same to the last pixel. Skips that half where there is no EGL context.
"""
import os
import pathlib
import re
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = sys.argv[1] if len(sys.argv) > 1 else "cc"
gl = ["tests/small_ring/test_gl.c", "src/nv2a_gl/nv2a_gfx_gl.c", "src/nv2a_gl/nv2a_smaa.c",
      "src/nv2a_gl/nv2a_shader_cache.c", "src/nv2a_gl/nv2a_uniforms.c", "src/nv2a_gl/nv2a_vsh.c"]
bad = []


def check(ok, what):
    print("ok:" if ok else "FAIL:", what)
    if not ok:
        bad.append(what)


with tempfile.TemporaryDirectory(prefix="small-ring-") as directory:
    exe = str(pathlib.Path(directory) / "cost")
    subprocess.run([cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-Isrc/nv2a_gl",
                    "tests/small_ring/test_cost.c", "-o", exe], cwd=root, check=True)
    check(subprocess.run([exe], timeout=60).returncode == 0, "the account")
    for name, flags, libs in (("OpenGL", [], ["-lGL"]),
                              ("OpenGL ES", ["-DNV2A_GLES=1"], ["-lGLESv2"])):
        print("---", name)
        exe = str(pathlib.Path(directory) / ("gl%d" % len(flags)))
        subprocess.run([cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Isrc/nv2a_gl"] + flags + gl
                       + ["-Wl,--wrap=glBufferData", "-o", exe, "-lEGL"] + libs + ["-lm"], cwd=root, check=True)
        procs = {}
        for way in ("0", "1", "ab"):
            env = dict(os.environ, RECOMP_GL_SMALL_RING=way)
            procs[way] = subprocess.Popen([exe], env=env, text=True, stdout=subprocess.PIPE,
                                          stderr=subprocess.STDOUT)
        out = {way: p.communicate(timeout=300)[0] for way, p in procs.items()}
        if "SKIP" in out["0"]:
            print("SKIP: no EGL context here")
            continue
        sums = {}
        for way, text in out.items():
            check(procs[way].returncode == 0, "%s: drawn with no GL error" % way)
            sums[way] = re.findall(r"^SUM (\w+)", text, re.M)
            print("\n".join("   " + way + ": " + line for line in text.splitlines()
                            if re.search(r"ring|DRAWCOST|TIME|FAIL", line)))
        check(len(sums["0"]) == 1 and sums["0"] == sums["1"] == sums["ab"],
              "the same pictures every way (%s)" % sums)
        check("through the ring" not in out["0"], "0 leaves the ring alone")
        stores = re.search(r"(\d+) small draws went through the ring, in (\d+) stores$", out["1"], re.M)
        check(bool(stores) and int(stores[1]) == 260 * 600 and int(stores[2]) > 3,
              "1 sends every small draw through it, over several stores")
        check(bool(stores) and "STORES %s\n" % stores[2] in out["1"],
              "and each of those is a new one from the driver, none written over")
        check("one at a time" in out["ab"].split("[DRAWCOST]", 1)[-1]
              and re.search(r"\[DRAWCOST\].*, ring: ", out["ab"]) is not None,
              "ab accounts for both ways")
print("FAILED: %s" % bad if bad else "PASSED")
sys.exit(1 if bad else 0)
