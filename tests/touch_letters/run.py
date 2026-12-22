"""The phone's touch controls letter their buttons with the Deck HUD's block
capitals. Android draws those views, so the letters are in Java there
(HudLetters.java) and in C in the HUD (src/nv2a_dk/dk_hudkit.c). This
compares the two: every letter's strokes, how far each one moves the next,
and the lean. Reads the sources only; nothing is compiled.
"""
import pathlib
import re

root = pathlib.Path(__file__).resolve().parents[2]
kit = (root / "src/nv2a_dk/dk_hudkit.c").read_text(encoding="utf-8")
java = (root / "launcher/android/java/io/github/eladerino/jsrfencore/HudLetters.java").read_text(encoding="utf-8")

NUM = r"-?\d+(?:\.\d+)?"


def ints(body):
    return [int(n) for n in re.findall(r"-?\d+", body)]


def rows(text, start):
    """The { ... } rows of the table that starts at `start`."""
    at = text.index(start)
    table = text[text.index("{\n", at) + 2:text.index("\n};" if start.startswith("g_") else "\n    };", at)]
    return [ints(re.sub(r"/\*.*?\*/|//.*", "", line)) for line in table.split("\n")]


def kit_letters():
    out = dict(zip("0123456789", rows(kit, "g_digits[10]")))
    out.update(zip("ABCDEFGHIJKLMNOPQRSTUVWXYZ", rows(kit, "g_upper[26]")))
    adv = {c: 6.0 for c in out}
    fn = kit[kit.index("static const signed char *glyph("):]
    fn = fn[:fn.index("\n}")]
    marks = {n: ints(b) for n, b in re.findall(r"static const signed char (\w+)\[\]\s*= \{(.*?)\};", fn)}
    for c, a, name in re.findall(r"case '(\\?.)':\s*(?:\*adv = (%s)f; )?return (\w+);" % NUM, fn):
        out[c[-1]] = marks[name]
        adv[c[-1]] = float(a) if a else 6.0
    adv["1"] = float(re.search(r"c == '1'\) \*adv = (%s)f" % NUM, fn).group(1))
    adv[" "] = float(re.search(r"default:\s*\*adv = (%s)f" % NUM, fn).group(1))
    return out, adv


def java_letters():
    out = dict(zip("0123456789", rows(java, "DIGITS = {")))
    out.update(zip("ABCDEFGHIJKLMNOPQRSTUVWXYZ", rows(java, "UPPER = {")))
    for c, body in re.findall(r"case '(\\?.)': return new byte\[\] \{(.*?)\};", java):
        out[c[-1]] = ints(body)
    fn = java[java.index("static float advance("):]
    fn = fn[:fn.index("\n    }")]
    letter, other = re.search(r"!= null \? (%s)f : (%s)f" % (NUM, NUM), fn).groups()
    adv = {c: float(letter) for c in out}
    adv[" "] = float(other)
    for line in fn.split("\n"):
        got = re.search(r"return (%s)f;" % NUM, line)
        for c in re.findall(r"case '(\\?.)'", line):
            adv[c[-1]] = float(got.group(1))
    return out, adv


a, a_adv = kit_letters()
b, b_adv = java_letters()
if len(a) != 49:
    raise SystemExit("touch_letters: read %d letters from the kit, not 49: has its table moved?" % len(a))
wrong = [c for c in sorted(set(a) | set(b)) if a.get(c) != b.get(c)]
wrong += ["advance of %r" % c for c in sorted(set(a_adv) | set(b_adv)) if a_adv.get(c) != b_adv.get(c)]
if re.search(r"#define LEAN (%s)f" % NUM, kit).group(1) != re.search(r"LEAN = (%s)f" % NUM, java).group(1):
    wrong.append("the lean")
if wrong:
    raise SystemExit("touch_letters: the phone's letters differ from the HUD's: " + ", ".join(wrong))
print("touch_letters: ok, %d letters the same" % len(a))
