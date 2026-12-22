"""The hazard trace against planted hazards, in draw_behind modes 0, 1 and 3.

Builds the real port/hazard_trace.c and port/draw_behind.c, the two wrappers
they hook cut verbatim from port/recomp_manual.c (sub_00013930, the draw, and
sub_001912A0, KickOff), all with JSRF_HAZARD_BUILD, and tests/hazard_trace/
gen.c, a stand-in for the generated code compiled through the real
templates/runtime/recomp_types.h with -DRECOMP_HAZARD_TRACE, against a fake
guest memory (tests/hazard_trace/test_main.c). gen.c's draw sets up each
planted hazard, and its MAIN functions complete them: MAIN writing a word the
draw read and reading one it wrote, through 8-, 16-, 32- and 64-bit, float,
double, vector-lane, MMX, memcpy, memset, locked and unaligned accesses, and
both writing one. Around them, what must stay out: the draw's own scratch
word (written, then read), read-only sharing, a read after MAIN's own write,
the stack and TIB, device registers, an interrupt's accesses and another host
thread's. 300 passes, then hazards.txt must list exactly the planted hazards,
each with its kind, its count (one per pass), its "open" count (none for the
one after the engine's KickOff), and, where addr2line is on PATH, the MAIN
and draw functions that made them. The [HAZARD] log line and the page summary
are checked too. One more run floods the tracer's table in one draw: words
are dropped and counted, the planted hazards still come out exact. With
draw_behind=2 the tracer must refuse, and with hazard_trace off it must
record nothing.

Also: recomp_types.h without -DRECOMP_HAZARD_TRACE must preprocess exactly as
the header did before the tracer (git, when the header has not changed
since; HZ_BASE_REF names another base), tools/switch/prof.sh's hazards.txt
mode must name the functions, and a micro-benchmark prints the cost of the
hooks on this host (informational).

POSIX only (pthreads, mmap); requires GCC on PATH.
"""
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time

if os.name == "nt":
    print("hazard_trace: skipped, POSIX only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
here = root / "tests/hazard_trace"
header = root / "templates/runtime/recomp_types.h"
manual = (root / "port/recomp_manual.c").read_text(encoding="utf-8")

PASSES = 300
WORDS = {
    "W_A": 0x00300000, "W_B": 0x00300010, "W_C": 0x00300020, "W_C2": 0x00300030,
    "W_D": 0x00300040, "W_E": 0x00300050, "W_X": 0x00300100, "W_U": 0x00300120,
    "W_L": 0x00300140, "W_Q": 0x00300150, "W_M": 0x00300160, "W_N": 0x00300170,
    "W_S": 0x01100000, "W_T": 0x01100040, "W_Z": 0x01100080, "W_R": 0x011000C0,
    "W_G": 0x011000D0, "W_H": 0x011000E0, "W_F": 0x011000F0, "W_K": 0x01100100,
}
PLAN = dict(WORDS, RAM=0x02000000, E_VA=0x00EFFE00, NV2A_PAGE=0xFD003000,
            NV2A_PUT=0xFD003240, MMIO_A=0xFE800010, BIG_VA=0x01400000,
            BIG_BYTES=0x00600000)
W = WORDS
K0, K1, K2 = "main-writes-exec-read", "main-reads-exec-write", "both-write"
# (word, kind, MAIN function, open): every one hit once a pass.
EXPECT = [
    (W["W_A"], K0, "logic_a", True), (W["W_B"], K1, "logic_a", True),
    (W["W_C2"], K2, "logic_a", True), (W["W_E"], K2, "logic_a", True),
    (W["W_K"], K0, "logic_a", True),
    (W["W_A"], K0, "logic_b", True), (W["W_X"] + 8, K1, "logic_b", True),
    (W["W_U"] + 4, K0, "logic_b", True), (W["W_L"], K1, "logic_b", True),
    (W["W_L"] + 4, K1, "logic_b", True), (W["W_Q"], K1, "logic_b", True),
    (W["W_Q"] + 4, K1, "logic_b", True), (W["W_M"] + 4, K1, "logic_b", True),
    (W["W_N"], K0, "logic_b", True), (W["W_S"] + 8, K0, "logic_b", True),
    (W["W_T"] + 16, K1, "logic_b", True), (W["W_Z"] + 12, K1, "logic_b", True),
    (W["W_R"], K1, "logic_b", True), (W["W_G"], K1, "logic_b", True),
    (W["W_G"] + 4, K1, "logic_b", True), (W["W_H"], K1, "logic_b", True),
    (W["W_F"], K0, "logic_after_kick", False),
]
# What the draw touches outside the stack, TIB and devices, in words.
DRAW_WORDS = 4 + 1 + 1 + 1 + 1 + 4 + 4 + 2 + 2 + 2 + 2 + 8 + 8 + 4 + 1 + 2 + 1
# Device accesses a pass: the draw's window store and load and its KickOff's
# two, MAIN's window load and store, its GPU store and its KickOff's two.
DEVICE_A_PASS = 9

fails = 0


def check(cond, what):
    global fails
    if not cond:
        fails += 1
        print(f"  FAIL: {what}")


def cut(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a)]


def gcc(*args, cwd=None):
    subprocess.run(["gcc", *map(str, args)], check=True, cwd=cwd)


# ---- recomp_types.h without the define ------------------------------------

SAMPLE = r"""#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
void f(void) {
    uint32_t x = MEM32(esi + 4) + MEM16(esi) + MEM8(esi + 2);
    int32_t y = SMEM32(edi) + SMEM16(edi) + SMEM8(edi); int64_t z = SMEM64(edi + 8);
    float fl = MEMF(ecx); double dd = MEMD(ecx + 8);
    MEMW32(esi, x); MEMW16(esi, y); MEMW8(esi, z); MEMWF(esi, fl); MEMWD(esi, dd); MEMW64(esi, z);
    PUSH32(esp, eax); POP32(esp, eax);
    xmm0 = XMM_MEM(ecx); XMM_STORE(edx, xmm0); XMM_LOAD_LOW(xmm1, ecx); XMM_STORE_HIGH(edx, xmm1);
    mm0 = MMX_MEM(ecx); MMX_STORE(edx, mm0);
    memcpy((void *)XBOX_PTR(edi), (void *)XBOX_PTR(esi), ecx); memset((void *)XBOX_PTR(edi), 0, ecx);
    eax = RECOMP_ATOMIC_ADD32(XBOX_PTR(ecx), 1); eax = RECOMP_ATOMIC_CAS32(XBOX_PTR(ecx), eax, 2);
}
"""
# The header's spellings: plain and fast guest memory (preprocessed as for
# the Switch), with plain and value loads, the store watch, the lane-wise XMM.
SPELLINGS = [
    [], ["-DRECOMP_STORE_WATCH"], ["-DRECOMP_PLAIN_LOADS"], ["-DRECOMP_XMM_NO_VECTOR"],
    ["-D__SWITCH__", "-D__aarch64__", "-D__BITINT_MAXWIDTH__=128"],
    ["-D__SWITCH__", "-D__aarch64__", "-D__BITINT_MAXWIDTH__=128", "-DRECOMP_PLAIN_LOADS"],
    ["-D__SWITCH__", "-D__aarch64__", "-D__BITINT_MAXWIDTH__=128", "-DRECOMP_VALUE_LOADS",
     "-DRECOMP_STORE_WATCH"],
]


def preprocess(inc, sample, flags):
    out = subprocess.run(["gcc", "-E", "-P", *flags, f"-I{inc}", str(sample)],
                         check=True, capture_output=True, text=True).stdout
    return "\n".join(l for l in out.splitlines() if l.strip())


def git(*args):
    r = subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else None


def base_header():
    """The header as it was before the tracer, or None with why."""
    rel = "templates/runtime/recomp_types.h"
    ref = os.environ.get("HZ_BASE_REF")
    if not ref:
        if git("rev-parse", "HEAD") is None:
            return None, "no git"
        intro = git("log", "--reverse", "--format=%H", "-S", "RECOMP_HAZARD_TRACE", "--", rel)
        if not intro:
            ref = "HEAD"            # not committed yet: HEAD is the header before it
        else:
            intro = intro.splitlines()[0]
            later = git("log", "--format=%H", f"{intro}..HEAD", "--", rel)
            if later:
                return None, ("the header has changed since the tracer came in; "
                              "HZ_BASE_REF=<commit> compares against another base")
            ref = intro + "^"
    text = git("show", f"{ref}:{rel}")
    return (text, ref) if text is not None else (None, f"no {rel} at {ref}")


with tempfile.TemporaryDirectory(prefix="hazard_trace-") as directory:
    d = pathlib.Path(directory)
    print("hazard_trace: recomp_types.h without RECOMP_HAZARD_TRACE")
    (d / "sample.c").write_text(SAMPLE, encoding="utf-8")
    text, ref = base_header()
    (d / "base").mkdir()
    for flags in SPELLINGS:
        now = preprocess(header.parent, d / "sample.c", flags)
        check("recomp_hz" not in now and "g_recomp_hz_phase" not in now,
              f"{' '.join(flags) or 'default'}: hazard hooks in the output without the define")
        if text is not None:
            (d / "base/recomp_types.h").write_text(text, encoding="utf-8")
            check(preprocess(d / "base", d / "sample.c", flags) == now,
                  f"{' '.join(flags) or 'default'}: preprocesses differently from {ref}")
        hooked = preprocess(header.parent, d / "sample.c", flags + ["-DRECOMP_HAZARD_TRACE"])
        check(hooked.count("recomp_hz_") > 20,
              f"{' '.join(flags) or 'default'}: the define adds no hooks")
    if text is not None:
        print(f"  {len(SPELLINGS)} spellings preprocess exactly as at {ref}")
    else:
        print(f"  compared with no earlier header: {ref}")

    # ---- the test program ---------------------------------------------------
    plan = "".join(f"#define {k} 0x{v:08X}u\n" for k, v in PLAN.items())
    (d / "plan.h").write_text(plan, encoding="utf-8")
    wrappers = ("""#include <stdint.h>
#include <stdlib.h>
#include <time.h>
extern __thread uint32_t g_esp;
extern void xbox_nv2a_kick(void);
extern void xbox_nv2a_hurry(int on);
extern void sub_001912A0_gen(void);
"""
                + cut(manual, "/* RECOMP_KICK_TIME=1 (options.txt", "\n/* ---- sub_00194210")
                + cut(manual, "extern void sub_00013930_gen(void);", "\n/* ---- sub_00013A80"))
    (d / "wrappers.c").write_text(wrappers, encoding="utf-8")
    inc = [f"-I{root / s}" for s in ("include", "src", "src/kernel", "src/platform")] + [f"-I{d}"]
    common = ["-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-pthread", "-fno-pie"]
    objs = []
    for src, defs, extra in [
        (root / "port/hazard_trace.c", ["-DJSRF_HAZARD_BUILD"], inc),
        (root / "port/draw_behind.c", ["-DJSRF_HAZARD_BUILD"], inc),
        (d / "wrappers.c", ["-DJSRF_HAZARD_BUILD"], inc),
        (here / "gen.c", ["-DRECOMP_HAZARD_TRACE"], [f"-I{header.parent}", f"-I{d}"]),
        (here / "test_main.c", [], inc),
    ]:
        obj = d / (src.stem + ".o")
        gcc(*common, *defs, *extra, "-c", src, "-o", obj)
        objs.append(obj)
    exe = d / "test"
    gcc("-no-pie", "-pthread", *objs, "-o", exe, "-lm")

    addr2line = shutil.which("addr2line")
    names = {}

    def name_of(addrs):
        """The outermost function of each address's inline chain."""
        todo = [a for a in addrs if a not in names and a != "?"]
        if not addr2line or not todo:
            return
        out = subprocess.run([addr2line, "-a", "-f", "-i", "-e", str(exe), *todo],
                             capture_output=True, text=True, check=True).stdout.splitlines()
        cur, k = None, 0
        for line in out:
            if re.fullmatch(r"0x[0-9a-f]+", line):
                cur, k = "0x" + (line[2:].lstrip("0") or "0"), 0
                continue
            if k % 2 == 0:
                names[cur] = line
            k += 1

    def parse(path):
        haz, pages = [], {}
        for line in path.read_text().splitlines():
            if line.startswith("#"):
                continue
            f = line.split()
            if f[0] == "page":
                pages[int(f[1], 16)] = (int(f[2]), int(f[3]), int(f[4]), f[5], f[6])
            else:
                haz.append((int(f[1], 16), f[0], int(f[2]), int(f[3]), f[4], f[5]))
        return haz, pages

    def run(label, env_extra, args=()):
        env = {k: v for k, v in os.environ.items()
               if k not in ("RECOMP_DRAW_BEHIND", "RECOMP_HAZARD")}
        env.update(env_extra)
        cwd = d / label
        cwd.mkdir()
        r = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True,
                           timeout=300, env=env, cwd=cwd)
        print(r.stdout, end="")
        check(r.returncode == 0, f"{label}: exit {r.returncode}\n{r.stderr}")
        return r, cwd / "hazards.txt"

    def check_trace(label, mode, big=False):
        print(f"hazard_trace: {label}")
        env = {"RECOMP_HAZARD": "1"}
        if mode is not None:
            env["RECOMP_DRAW_BEHIND"] = str(mode)
        r, path = run(label, env, (PASSES, 5) if big else (PASSES,))
        line = next((l for l in r.stderr.splitlines() if l.startswith(f"[HAZARD] {PASSES} passes")), "")
        check(line, f"{label}: no [HAZARD] {PASSES} passes line")
        if not path.exists():
            check(False, f"{label}: no hazards.txt")
            return None
        haz, pages = parse(path)
        name_of([h[4] for h in haz] + [h[5] for h in haz])
        # Keyed by function where addr2line can name it; without it two
        # entries share (word, kind), so each key holds a list.
        got = {}
        for word, kind, n, n_open, main, exec_pc in haz:
            key = (word, kind, names.get(main, main) if addr2line else None)
            got.setdefault(key, []).append((n, n_open, names.get(exec_pc, exec_pc)))
        for word, kind, fn, opened in EXPECT:
            key = (word, kind, fn if addr2line else None)
            if not got.get(key):
                check(False, f"{label}: missing {kind} {word:08x} from {fn}")
                continue
            n, n_open, xfn = got[key].pop(0)
            want_open = PASSES if opened else 0
            check(n == PASSES and n_open == want_open,
                  f"{label}: {kind} {word:08x} ({fn}) count {n} open {n_open}, "
                  f"expected {PASSES} and {want_open}")
            if addr2line:
                check(xfn == "sub_00013930_gen",
                      f"{label}: {kind} {word:08x}: the draw's access named {xfn}")
        for key, left in got.items():
            for v in left:
                check(False, f"{label}: unplanted {key[1]} {key[0]:08x} from {key[2]} {v}")
        # Pages: the image page holds 13 entries at 12 words, the heap page 9.
        img, heap = pages.get(0x00300000), pages.get(0x01100000)
        check(img == (13 * PASSES, 13 * PASSES, 12, "4/7/2", "image"),
              f"{label}: page 00300000 {img}")
        check(heap == (9 * PASSES, 8 * PASSES, 9, "3/6/0", "heap"),
              f"{label}: page 01100000 {heap}")
        check(len(pages) == 2, f"{label}: {len(pages)} pages listed")
        want = (f"the last draw touched {DRAW_WORDS} words", "22 hazards (7 " + K0
                + ", 13 " + K1 + ", 2 " + K2 + ") at 21 words on 2 pages",
                f"{22 * PASSES} hits, {21 * PASSES} before an engine KickOff",
                "0 collisions", f"{DEVICE_A_PASS * PASSES} device accesses",
                f"{2 * PASSES} in interrupts or DPCs", "hazards.txt written")
        for w in want:
            check(w in line, f"{label}: [HAZARD] line lacks \"{w}\": {line}")
        dropped = re.search(r"dropped (\d+) words and (\d+) hazards", line)
        if big:
            check(dropped and int(dropped.group(1)) > 0 and dropped.group(2) == "0",
                  f"{label}: the flood dropped no words: {line}")
        else:
            check(dropped and dropped.group(1) == "0" and dropped.group(2) == "0",
                  f"{label}: dropped words or hazards: {line}")
        # The overlap budget: every pass has its first open hazard at the
        # same planted access, the first thing MAIN does after the draw, and
        # what a cut could hide never exceeds the draw nor the mode 2 bound.
        bud = next((l for l in r.stderr.splitlines()
                    if l.startswith(f"[HAZARD] overlap budget, last {PASSES} passes")), "")
        m = re.search(r"draw ([\d.]+) ms .*hideable per pass: ([\d.]+) ms waiting at the first "
                      r"hazard, ([\d.]+) ms at the first KickOff; (\d+) of (\d+) passes had an "
                      r"open hazard, most often first: (\S+) ([0-9a-f]{8}) \((\d+)\)", bud)
        check(m and m.group(4) == m.group(5) == m.group(8) == str(PASSES)
              and float(m.group(2)) <= float(m.group(3)) + 0.01,
              f"{label}: overlap budget line: {bud}")
        if m:
            first_word = (int(m.group(7), 16), m.group(6))
            check(first_word in {(w, k) for w, k, _, o in EXPECT if o},
                  f"{label}: first open hazard {first_word} is not a planted open one")
        text = path.read_text()
        check("# overlap budget, last" in text and "# first " in text,
              f"{label}: hazards.txt has no overlap budget section")
        print("  " + line[:150] + ("..." if len(line) > 150 else ""))
        if bud: print("  " + bud[:150] + ("..." if len(bud) > 150 else ""))
        return path

    first = check_trace("mode 0", None)
    check_trace("mode 1", 1)
    check_trace("mode 3", 3)
    check_trace("mode 0, one draw floods the table", None, big=True)
    if not addr2line:
        print("  (addr2line not found: functions not checked)")

    print("hazard_trace: draw_behind=2 and hazard_trace off")
    r, path = run("mode 2", {"RECOMP_HAZARD": "1", "RECOMP_DRAW_BEHIND": "2"}, (20,))
    check("[HAZARD] hazard_trace=1 with draw_behind=2: refused" in r.stderr
          and r.stderr.count("[HAZARD]") == 1, f"mode 2: not refused once: {r.stderr[-600:]}")
    check(not path.exists(), "mode 2: hazards.txt written")
    r, path = run("off", {}, (20,))
    check("the tracer is off" in r.stderr and r.stderr.count("[HAZARD]") == 1,
          f"off: {r.stderr[-400:]}")
    check(not path.exists(), "off: hazards.txt written")
    print("  refused with draw_behind=2, silent when off")

    # ---- prof.sh's hazards.txt mode, on this host's binary -----------------
    if first and addr2line:
        print("hazard_trace: tools/switch/prof.sh hazards.txt")
        fake = d / "nro" / "hazards.txt"
        fake.parent.mkdir()
        fake.write_text(re.sub(r"\b0x([0-9a-f]+)\b", r"nro+0x\1", first.read_text()))
        r = subprocess.run(["bash", str(root / "tools/switch/prof.sh"), str(fake), str(exe)],
                           capture_output=True, text=True, env=dict(os.environ, ADDR2LINE=addr2line))
        body = [l for l in r.stdout.splitlines() if not l.startswith("#")]
        check(r.returncode == 0 and len(body) == len(EXPECT) + 2
              and all("nro+" not in l for l in body)
              and sum("logic_b sub_00013930_gen" in l for l in body) == 16,
              f"prof.sh: {r.returncode} {r.stderr[-300:]}\n" + "\n".join(body[:5]))
        print(f"  {len(body)} lines named, e.g. {body[0] if body else ''}")

    # ---- what the hooks cost on this host (informational) --------------
    bench = r"""#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_fs_base = 0x1000;
RECOMP_TLS int g_fp_top; RECOMP_TLS double g_fp_stack[8];
ptrdiff_t g_xbox_mem_offset; size_t g_xbox_total_ram = 32u << 20;
uint32_t recomp_mmio_read(uint32_t a, unsigned s) { (void)a; (void)s; return 0; }
void recomp_mmio_write(uint32_t a, uint32_t v, unsigned s) { (void)a; (void)v; (void)s; }
uint32_t xbox_current_thread_stack_top(void) { return 0; }
int xbox_guest_in_callback_here(void) { return 0; }
int hazard_trace_draw_enter(uint32_t esp); void hazard_trace_draw_leave(int token);
/* A read and a write a turn, over 2 MB: 64K words read, 64K written. */
__attribute__((noinline)) static uint32_t work(int turns)
{
    uint32_t s = 0; int i;
    for (i = 0; i < turns; i++) {
        uint32_t a = 0x00400000u + ((uint32_t)i * 4u & 0x3FFFCu);
        s += MEM32(a); MEMW32(a + 0x100000u, s + (uint32_t)i);
    }
    return s;
}
static double ns(int turns)
{
    struct timespec a, b; double best = 1e30; int k;
    for (k = 0; k < 5; k++) {
        clock_gettime(CLOCK_MONOTONIC, &a); g_eax += work(turns); clock_gettime(CLOCK_MONOTONIC, &b);
        double t = ((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec)) / (2.0 * turns);
        if (t < best) best = t;
    }
    return best;
}
int main(void)
{
    uint8_t *m = mmap(NULL, 1ull << 32, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    mprotect(m, 32u << 20, PROT_READ | PROT_WRITE);
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)m;
    printf("%.2f", ns(1 << 22));
#ifdef RECOMP_HAZARD_TRACE
    { int t = hazard_trace_draw_enter(0x00EFFE00u);
      printf(" %.2f", ns(1 << 22));
      hazard_trace_draw_leave(t);
      printf(" %.2f", ns(1 << 22)); }
#endif
    printf("\n");
    return 0;
}
"""
    (d / "bench.c").write_text(bench, encoding="utf-8")
    flags = ["-std=gnu11", "-O2", "-w", f"-I{header.parent}"]
    gcc(*flags, d / "bench.c", "-o", d / "bench0")
    gcc(*flags, "-DRECOMP_HAZARD_TRACE", d / "bench.c", "-c", "-o", d / "bench1.o")
    gcc("-std=gnu11", "-O2", "-w", *inc, "-DJSRF_HAZARD_BUILD", "-c",
        root / "port/hazard_trace.c", "-o", d / "hz_bench.o")
    gcc(d / "bench1.o", d / "hz_bench.o", "-o", d / "bench1")
    env = {k: v for k, v in os.environ.items() if k != "RECOMP_DRAW_BEHIND"}
    base = float(subprocess.run([str(d / "bench0")], capture_output=True, text=True,
                                check=True, cwd=d).stdout)
    idle = float(subprocess.run([str(d / "bench1")], capture_output=True, text=True,
                                check=True, cwd=d, env=env).stdout.split()[0])
    on = subprocess.run([str(d / "bench1")], capture_output=True, text=True, check=True,
                        cwd=d, env=dict(env, RECOMP_HAZARD="1")).stdout.split()
    print("hazard_trace: cost per guest access on this host, a tight read/write loop "
          "(informational; lifted code does more between accesses)")
    print(f"  normal build {base:.2f} ns; hazard build, tracer off {idle:.2f} ns "
          f"(+{idle - base:.2f}); recording the draw {float(on[1]):.2f} ns, "
          f"MAIN after it {float(on[2]):.2f} ns")

print("  ok" if not fails else f"  FAILED ({fails})")
sys.exit(1 if fails else 0)
