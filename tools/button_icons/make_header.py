"""Bake the menu's button icons into src/nv2a_dk/dk_button_icons.h.

    python3 tools/button_icons/make_header.py [--check]

The art is Kenney's Input Prompts (CC0, LICENSES/CC0-Kenney-Input-Prompts.txt).
Each SVG is one white shape made of straight and quadratic edges, so a small
scanline filler here is enough and the build needs no image library. What is
kept is coverage alone, four bits a pixel: the menu tints the shape to match
its look. --check fails if the header is not what the SVGs make.
"""
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).resolve().parent
OUT = HERE.parents[1] / "src" / "nv2a_dk" / "dk_button_icons.h"
CELL = 48      # near the size a row draws at 1080p, so it is never blown up
SUB = 8        # samples a side in each pixel

# In pad_remap.h's PAD_SRC_* order from PAD_SRC_SOUTH: by seat, so the
# bottom face button is Nintendo's B.
ICONS = ["switch_button_b", "switch_button_a", "switch_button_y", "switch_button_x",
         "switch_button_l", "switch_button_r", "switch_button_zl", "switch_button_zr",
         "switch_stick_l_press", "switch_stick_r_press", "switch_button_plus"]


def edges(d):
    """The path's outline as line segments, curves cut into eight."""
    out, start, at, cmd = [], None, None, None
    tok = re.findall(r"[MLQ]|-?[\d.]+", d)
    i = 0
    while i < len(tok):
        if tok[i] in "MLQ":
            cmd = tok[i]
            i += 1
        n = 4 if cmd == "Q" else 2
        v = [float(t) for t in tok[i:i + n]]
        i += n
        if cmd == "M":
            if start is not None and at != start:
                out.append((at, start))
            start = at = (v[0], v[1])
            cmd = "L"
        elif cmd == "L":
            out.append((at, (v[0], v[1])))
            at = (v[0], v[1])
        else:
            p0, p1, p2 = at, (v[0], v[1]), (v[2], v[3])
            for k in range(1, 9):
                t = k / 8
                q = tuple((1 - t) ** 2 * a + 2 * t * (1 - t) * b + t * t * c for a, b, c in zip(p0, p1, p2))
                out.append((at, q))
                at = q
    if start is not None and at != start:
        out.append((at, start))
    return out


def bake(svg):
    text = svg.read_text()
    if not re.search(r'width="64" height="64"', text):
        raise SystemExit(f"{svg.name}: not a 64 x 64 picture")
    segs = [e for d in re.findall(r' d="([^"]*)"', text) for e in edges(d)]
    n = CELL * SUB
    cover = [0] * (CELL * CELL)
    for sy in range(n):
        y = (sy + 0.5) * 64 / n
        xs = []
        for (x0, y0), (x1, y1) in segs:
            if (y0 <= y) != (y1 <= y):
                xs.append((x0 + (y - y0) * (x1 - x0) / (y1 - y0), 1 if y1 > y0 else -1))
        xs.sort()
        wind = 0
        for (xa, w), (xb, _) in zip(xs, xs[1:]):
            wind += w
            if wind:
                for sx in range(max(0, round(xa * n / 64)), min(n, round(xb * n / 64))):
                    cover[(sy // SUB) * CELL + sx // SUB] += 1
    return [round(c * 15 / (SUB * SUB)) for c in cover]


def header():
    rows = []
    for name in ICONS:
        px = bake(HERE / f"{name}.svg")
        packed = [px[i] << 4 | px[i + 1] for i in range(0, len(px), 2)]
        rows.append(f"    {{ /* {name} */")
        for i in range(0, len(packed), 24):
            rows.append("      " + ",".join(str(b) for b in packed[i:i + 24]) + ",")
        rows.append("    },")
    return "\n".join([
        "/* dk_button_icons.h -- the Controller page's button pictures.",
        " * Made by tools/button_icons/make_header.py from Kenney's Input Prompts",
        " * (www.kenney.nl, CC0); don't edit it by hand. One cell a button in",
        " * pad_remap.h's PAD_SRC_* order from PAD_SRC_SOUTH, coverage only, four",
        " * bits a pixel with the left pixel in the high half. */",
        "#ifndef DK_BUTTON_ICONS_H",
        "#define DK_BUTTON_ICONS_H",
        "#include <stdint.h>",
        f"#define DK_ICON_CELL {CELL}",
        f"#define DK_ICON_COUNT {len(ICONS)}",
        "static const uint8_t k_button_icons[DK_ICON_COUNT][DK_ICON_CELL * DK_ICON_CELL / 2] = {",
        *rows, "};", "#endif", ""])


if __name__ == "__main__":
    text = header()
    if "--check" in sys.argv:
        if not OUT.exists() or OUT.read_text() != text:
            raise SystemExit("dk_button_icons.h is not what the SVGs make: run make_header.py")
        print("dk_button_icons.h matches the SVGs")
    else:
        OUT.write_text(text)
        print(f"wrote {OUT.relative_to(HERE.parents[1])}")
