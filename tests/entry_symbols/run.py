#!/usr/bin/env python3
"""Nothing is defined both in port/main.c and in a platform's own entry file.

Android and the Switch link main.c beside jsrf_android.c or jsrf_switch.c, so a
function in both stops the build at its last step, after an hour of compiling
(recomp_version did, on both). Read as each platform has it, with the other
side of every #if for it left out; only the #if lines that ask for __ANDROID__
or __SWITCH__ alone are followed, and anything else is taken as there.
"""
import pathlib
import re

root = pathlib.Path(__file__).resolve().parents[2]
ENTRY = {"__ANDROID__": "port/android/jsrf_android.c", "__SWITCH__": "port/switch/jsrf_switch.c", None: None}
FUNCTION = re.compile(r"^(?!static\b|extern\b|typedef\b|return\b|else\b)[A-Za-z_][\w \*]*?[ \*](\w+)\s*\([^;{}]*\)\s*\{", re.M)


def known(cond, platform):
    """True or False when the line asks only for the two platforms, else None."""
    names = re.findall(r"[A-Za-z_]\w*", cond.replace("defined", ""))
    if not names or any(n not in ENTRY for n in names):
        return None
    cond = re.sub(r"defined\s*\(?\s*(\w+)\s*\)?", lambda m: str(m.group(1) == platform), cond)
    if re.search(r"[A-Za-z_]\w*", re.sub(r"True|False", "", cond)):
        return None
    return bool(eval(cond.replace("&&", " and ").replace("||", " or ").replace("!", " not ").strip()))


def seen(text, platform):
    out, stack = [], []         # each #if: is this side there, was a side before it taken for sure
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group().count("\n"), text, flags=re.S).replace("\\\n", " ")
    for line in text.split("\n"):
        m = re.match(r"\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)", re.sub(r"//.*", "", line))
        if not m:
            if all(s[0] for s in stack):
                out.append(line)
            continue
        kind, cond = m.groups()
        if kind in ("if", "ifdef", "ifndef"):
            k = known({"if": "%s", "ifdef": "defined(%s)", "ifndef": "!defined(%s)"}[kind] % cond.strip(), platform)
            stack.append([k is not False, k is True])
        elif kind == "elif":
            k = known(cond, platform)
            stack[-1] = [not stack[-1][1] and k is not False, stack[-1][1] or k is True]
        elif kind == "else":
            stack[-1][0] = not stack[-1][1]
        else:
            stack.pop()
    return "\n".join(out)


def functions(path, platform):
    return set(FUNCTION.findall(seen((root / path).read_text(), platform)))


bad = 0
for platform, entry in ENTRY.items():
    main = functions("port/main.c", platform)
    if len(main) < 3:
        raise SystemExit("entry_symbols: port/main.c can't be read any more")
    if entry is None:
        if "recomp_version" not in main:
            bad = 1
            print("entry_symbols: a desktop build has no recomp_version")
        continue
    own = functions(entry, platform)
    if "recomp_version" not in own:
        bad = 1
        print("entry_symbols: %s has no recomp_version" % entry)
    for name in sorted(main & own):
        bad = 1
        print("entry_symbols: %s is in port/main.c and %s" % (name, entry))
if bad:
    raise SystemExit("entry_symbols: FAIL")
print("entry_symbols: all hold")
