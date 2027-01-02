"""Small draws by the ring (RECOMP_GL_SMALL_RING) and the account of what a
frame's draws cost (draw_cost.h).

test_cost.c: the account alone. test_switches.c: that the options a player's
options.txt can set leave the vertex cache on (test build vc276's small_draws
turned it off, and every draw in the game went through the ring). test_gl.c:
nv2a_gfx_gl.c as the engine builds it, on a headless EGL context, for OpenGL
3.3 core and for OpenGL ES: the same 260 frames drawn the old way, by the ring
and each in turn, and with drivers that are slow, have no such buffers or are
never done, must come out the same to the last pixel. Skips that half where
there is no EGL context.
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
wraps = ["glBindVertexArray", "glMapBufferRange", "glClientWaitSync"]
RING = "RECOMP_GL_SMALL_RING"
runs = {        # name: environment
    "0": {RING: "0"},
    "1": {RING: "1"},
    "ab": {RING: "ab"},
    "late": {RING: "1", RING + "_AFTER": "0.25"},
    "default": {RING: "1", RING + "_AFTER": ""},
    "slow": {RING: "1", "RING_TEST": "slow"},
    "slow ab": {RING: "ab", "RING_TEST": "slow"},
    "nomap": {RING: "ab", "RING_TEST": "nomap"},
    "busy": {RING: "1", "RING_TEST": "busy"},
}
bad = []


def check(ok, what):
    print("ok:" if ok else "FAIL:", what)
    if not ok:
        bad.append(what)


with tempfile.TemporaryDirectory(prefix="small-ring-") as directory:
    directory = pathlib.Path(directory)
    exe = str(directory / "cost")
    subprocess.run([cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-Isrc/nv2a_gl",
                    "tests/small_ring/test_cost.c", "-o", exe], cwd=root, check=True)
    check(subprocess.run([exe], timeout=60).returncode == 0, "the account")

    text = (root / "src/nv2a_gl/nv2a_gl.c").read_text(encoding="utf-8")
    start = text.index("#if defined(_WIN32)\n#  define VC_ENVIRON")
    (directory / "cut_switches.h").write_text(
        text[start:text.index("static int vc_on(void)", start)], encoding="utf-8")
    exe = str(directory / "switches")
    subprocess.run([cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(directory),
                    "tests/small_ring/test_switches.c", "-o", exe], cwd=root, check=True)
    clean = {k: v for k, v in os.environ.items() if not k.startswith("RECOMP_")}

    def switch(*names):
        return subprocess.run([exe, *names], env=clean, text=True, capture_output=True,
                              check=True).stdout.strip()

    android = (root / "port/android/jsrf_android.c").read_text(encoding="utf-8")
    options = sorted(set(re.findall(r'"(RECOMP_GL_\w+)"', android)) | {RING, RING + "_AFTER", "RECOMP_GL_DRAWCOST"})
    check(RING in android, "small_draws is one of the phone's options")
    env = android[android.index("k_env[][2] = {"):android.index("};", android.index("k_env[][2] = {"))]
    opts = android[android.index("k_opts[] = {"):android.index("};", android.index("k_opts[] = {"))]
    check('{ "' + RING + '", "1" }' in env, "the phone has it on")
    check(RING + "_AFTER" not in env and "RECOMP_GL_DRAWCOST" not in env,
          "after the usual wait, and with no account")
    check(re.search(r'{ "small_draws", +"' + RING + '", +0 }', opts) is not None, "small_draws in options.txt wins")
    others = [p.relative_to(root).as_posix() for d in ("src", "port") for p in (root / d).rglob("*")
              if p.suffix in (".c", ".h", ".cpp", ".sh", ".py", ".txt", ".cmd", ".ps1")
              and "src/nv2a_gl" not in p.as_posix() and RING in p.read_text(encoding="utf-8", errors="replace")]
    check(others == ["port/android/jsrf_android.c"], "only the phone has it on (%s)" % ", ".join(others))
    for name in options:
        check(switch(name) == "-", name + " leaves the vertex cache on")
    check(switch("RECOMP_GL_VTXDUMP") == "RECOMP_GL_VTXDUMP", "a debugging switch still turns it off")

    for name, flags, libs in (("OpenGL", [], ["-lGL"]),
                              ("OpenGL ES", ["-DNV2A_GLES=1"], ["-lGLESv2"])):
        print("---", name)
        exe = str(directory / ("gl%d" % len(flags)))
        subprocess.run([cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Isrc/nv2a_gl"] + flags + gl
                       + ["-Wl,--wrap=" + w for w in wraps] + ["-o", exe, "-lEGL"] + libs + ["-lm"],
                       cwd=root, check=True)
        out, code = {}, {}
        ways = list(runs)
        for group in (ways[:5], ways[5:]):
            procs = {way: subprocess.Popen([exe], env={**clean, RING + "_AFTER": "0", **runs[way]},
                                           text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                     for way in group}
            for way, p in procs.items():
                out[way] = p.communicate(timeout=300)[0]
                code[way] = p.returncode
        if "SKIP" in out["0"]:
            print("SKIP: no EGL context here")
            continue
        sums, went = {}, {}
        for way, log in out.items():
            check(code[way] == 0, "%s: drawn with no GL error" % way)
            sums[way] = re.findall(r"^SUM (\w+)", log, re.M)
            went[way] = [int(n) for n in re.findall(
                r"(\d+) small draws went through the ring in (\d+) frames; (\d+) frames found .*?, (\d+) draws",
                log)[0]] if "went through the ring" in log else None
            print("\n".join("   " + way + ": " + line for line in log.splitlines()
                            if re.search(r"\bring\b|DRAWCOST|TIME|MAPS|FAIL", line)))
        check(len(sums["0"]) == 1 and all(s == sums["0"] for s in sums.values()),
              "the same pictures every way (%s)" % sums)
        check("ring" not in out["0"], "0 leaves the ring alone")
        draws, frames, busy, full = went["1"]
        # The swap after the last frame starts one more, which may have a part or not.
        check(draws in (156000 - 600 * busy, 156600 - 600 * busy) and frames + busy == 261 and frames > 50
              and not full,
              "1 sends every small draw of a frame through it, in every frame that has a part")
        check("MAPS 1 WAITS 0" in out["1"], "mapped once for the whole run, and no fence waited for")
        check("one at a time" in out["ab"].split("[DRAWCOST]", 1)[-1]
              and re.search(r"\[DRAWCOST\].*, ring: ", out["ab"]) is not None,
              "ab accounts for both ways")
        check("for the first 90 seconds" in out["default"] and went["default"][0] == 0
              and "MAPS 0" in out["default"], "left to itself it starts 90 seconds in, and not before")
        check("the ring starts now" in out["late"] and 0 < went["late"][1] + went["late"][2] < 260,
              "a wait ends by itself")
        for way in ("slow", "slow ab"):
            check("given up for this run" in out[way] and "took too long" in out[way]
                  and went[way][0] <= 3 * 251 and went[way][1] == 3,
                  way + ": each slow frame stopped part way, and given up for good at the third")
        check("DRAWCOST" in out["slow ab"] and ", ring: " not in out["slow ab"],
              "and the old way is still accounted for, alone")
        check("no buffers that stay mapped" in out["nomap"] and went["nomap"][0] == 0,
              "a driver without them: the old way, and the log says so")
        check(went["busy"][1] == 4 and went["busy"][2] == 257,
              "a part the chip is not done with is never written over")
print("FAILED: %s" % bad if bad else "PASSED")
sys.exit(1 if bad else 0)
