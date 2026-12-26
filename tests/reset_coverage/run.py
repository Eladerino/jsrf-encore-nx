"""RESET ALL SETTINGS coverage for the GRAFFITI page (row 1090,
review 3).

Claude's review found reset_apply reset every persisted row
through its setter except the GRAFFITI page's two toggles:
ALLOW TAG REMOVAL (k_sw[SW_GRFI_REMOVE], shipped OFF) and
GRAFFITI IMPORT (grfirow_set, shipped ON). This suite pins the
fix at the source and prints the page's coverage list:

- every CHECK / CHECKA row in k_graffiti_rows is covered by
  reset_apply (a switch row by switch_reset on its index, a
  plain row by a call to its setter);
- the two graffiti resets sit inside reset_apply's
  XBOXRECOMP_ENCORE_MENU block, after its touch_forget() --
  grfirow_set exists only in Encore builds, so outside the
  guard the file would not compile in a stock build;
- the page's remaining rows (BUTTON / CHOICEA pickers, INFO)
  hold no persisted setting, so there is nothing to reset.

Source-level only; no compile.
"""
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parents[2]
menu = (root / "src/nv2a_dk/nv2a_dk_menu.c").read_text()

fails = []


def check(cond, msg):
    if not cond:
        fails.append(msg)
    return cond


# ---- k_graffiti_rows -------------------------------------------------
g0 = menu.index("static const DkRow k_graffiti_rows[]")
g1 = menu.index("};", g0)
graffiti = menu[g0:g1]

# ---- reset_apply's body (brace-counted) ------------------------------
r0 = menu.index("static void reset_apply(void)")
brace = menu.index("{", r0)
depth = 0
r1 = None
for i in range(brace, len(menu)):
    if menu[i] == "{":
        depth += 1
    elif menu[i] == "}":
        depth -= 1
        if depth == 0:
            r1 = i
            break
assert r1 is not None
reset = menu[r0:r1]

# ---- the coverage list ------------------------------------------------
print("GRAFFITI page coverage under RESET ALL SETTINGS:")
covered_any = False
for line in graffiti.splitlines():
    m = re.match(r"\s+(CHECKA|CHECK|CHOICEA|BUTTON|INFO|SECTION)\(", line)
    if not m:
        continue
    kind = m.group(1)
    label = re.search(r'\(\s*"([^"]+)"', line)
    label = label.group(1) if label else "?"
    if kind == "CHECKA":
        idx = re.search(r",\s*(SW_[A-Z_0-9]+)\)\s*,?\s*$", line)
        check(idx is not None, f"CHECKA row {label}: no switch index parsed")
        if idx:
            want = f"switch_reset(&k_sw[{idx.group(1)}],"
            ok = want in reset
            covered_any |= ok
            print(f"  {label:<20} switch {idx.group(1):<16} "
                  f"{'reset' if ok else 'NOT RESET'}")
            check(ok, f"{label} ({idx.group(1)}) is not reset by reset_apply")
    elif kind == "CHECK":
        setter = re.search(r",\s*([a-z_0-9]+_set)\)\s*,?\s*$", line)
        check(setter is not None, f"CHECK row {label}: no setter parsed")
        if setter:
            ok = f"{setter.group(1)}(" in reset
            covered_any |= ok
            print(f"  {label:<20} setter {setter.group(1):<16} "
                  f"{'reset' if ok else 'NOT RESET'}")
            check(ok, f"{label} ({setter.group(1)}) is not reset by reset_apply")
    else:
        print(f"  {label:<20} {kind:<16} no persisted setting (picker/info)")

check(covered_any, "no graffiti toggle was found covered at all")

# ---- the two resets sit in the Encore block, after touch_forget() -----
e0 = reset.index("#if defined(XBOXRECOMP_ENCORE_MENU)")
e1 = reset.index("#endif", e0)
encore_block = reset[e0:e1]
tf = encore_block.index("touch_forget();")
for line_txt in ("switch_reset(&k_sw[SW_GRFI_REMOVE], 0);",
                 "grfirow_set(0, 1);"):
    pos = encore_block.find(line_txt)
    check(pos > tf, f"{line_txt} is not inside reset_apply's Encore "
                    f"block after touch_forget()")

# ---- the SOUND section: every row but the phone's is put back too ------
m0 = menu.index("static const DkRow k_music_rows[]")
s0 = menu.index('SECTION("SOUND")', m0)
sound = menu[s0:menu.index('SECTION("DISTRICT SOUNDTRACKS")', s0)]
names = re.findall(r'^\s+(?:CHECK|CHOICEA?)\("([^"]+)".*?\b([a-z_0-9]+_set)\b', sound, re.M)
check(len(names) == sum(sound.count(k + '("') for k in ("CHECK", "CHOICE", "CHOICEA")), "a SOUND row was not parsed")
for label, setter in names:
    check(f"{setter}(" in reset, f"{label} ({setter}) is not reset by reset_apply")
check("for (int i = 0; i < 3; i++) mix_set(i, 20);" in reset, "a level is not reset to 100")
check(len(re.findall(r"\bmix_set\b", sound)) == 3, "not three levels in SOUND")

if fails:
    for f in fails:
        print(f"FAIL: {f}", file=sys.stderr)
    sys.exit(1)
print("reset_coverage: the GRAFFITI page's persisted toggles and the SOUND rows are all reset")
