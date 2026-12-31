"""Draw the Encore phone and pack it into src/nv2a_dk/phone/*.eph.

    python3 tools/phone_art/make_packs.py [--check] [--shots DIR] [phone-pearl-x2 watch-deck-x3 radio-cyan-x2 ...]

The phone is a model made of numbers (model.py), coloured and inked
(shade.py), with its key legends, paint and maker's label drawn on
(decals.py). Every drawing the phone's code shows (POSE below, and the four
keys held down), for each of the five covers at two and three pixels a phone
pixel, goes into one pack, with the four charms. dk_phone_geom.h, where the
two displays and the charm's cord sit on each drawing, comes from the same
numbers.

The watch (watch.py) and the radio (radio.py), the phone's other shells, have
packs of their own. Each is the same all through a move but for how far it
tips or turns, so it has four drawings, each shown at several heights, and one
for each key held; their charms are the phone's packs'.

With no names it makes all thirty and the header. --check writes nothing and
fails if what is in the tree is not what these files make. --shots also
leaves every drawing as a PNG in DIR. It needs numpy, Pillow and numba, and
takes some minutes; the game's build needs none of it.
"""
import argparse
import os
import pathlib
import struct
import sys
from multiprocessing import Pool

os.environ.setdefault("NUMBA_NUM_THREADS", "1")
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import numpy as np
from PIL import Image

import decals
import radio
import watch
from model import CHARMS, EYE, ID, LCD, SUB, Mesh, build, strap
from shade import F, VPY, pose, render, rotx, roty, rotz

ROOT = pathlib.Path(__file__).resolve().parents[2]
ART, GEOM = ROOT / "src/nv2a_dk/phone", ROOT / "src/nv2a_dk/dk_phone_geom.h"
COVERS = ("pearl", "deck", "spray", "cyan", "silver")
OTHER = {"watch": watch, "radio": radio}         # the shells beside the phone
SS = 3                          # samples a side in each pixel

# The hinge axis' height, the base's tilt, the lid's angle from open, and the whole phone's turn and lean.
POSE = {
    "flip0": (266, 2, 172, 3, 1), "flip1": (256, 6, 142, 6, 1.5), "flip2": (258, 12, 104, 7, 1.5), "flip3": (272, 18, 62, 5, 1),
    "flip4": (288, 22, 24, 2, .5), "flip5": (300, 22, -3, 0, .4), "flip6": (296, 19.5, 1, 0, -.2),
    "rise0": (352, 0, 176, 6, 3), "rise1": (300, 0, 176, 3, 1.5), "rise2": (266, 0, 176, -1, -.6), "rise3": (256, 0, 176, 0, .3),
    "shut0": (300, 20, 34, 0, 0), "shut1": (296, 12, 92, 3, 1), "shut2": (290, 4, 150, 3, 1), "shut3": (294, 0, 176, 0, -.5),
    "shut4": (322, 0, 176, -1, -1), "shut5": (362, 0, 176, -2, -2), "shut6": (420, 0, 176, -2, -2),
    "peek": (262, 0, 176, 0, 0),
    "rest": (298, 20, 0, 0, 0),
}
KEYS = {"left": ("L", 2), "right": ("R", 0), "down": ("", 1), "up": ("", 3)}    # the soft key that goes down, the arrow that lights
W, H, CX = 248, 360, 124        # the canvas, in phone pixels, and the hinge's middle on it
CHARM_AT = 3.4                  # the cord's links when the charms were drawn; the game's cord is shorter, and only hangs them higher


def turn(name):
    _, _, _, yaw, roll = POSE[name]
    return rotz(np.radians(roll)) @ roty(np.radians(yaw))


def straight(pm):
    """Premultiplied floats to straight-alpha bytes."""
    a = pm[..., 3:]
    rgb = np.where(a > 0, pm[..., :3] * 255 / np.maximum(a, 1e-6), 0)
    return rgb, a


def body(job):
    """One drawing of the phone, cut to what it covers, and where that is from the hinge axis."""
    cover, z, name, key = job
    press, lit = KEYS[key] if key else ("", None)
    hinge, tilt, lid_open, yaw, roll = POSE[name]
    lid, base = build(press=set(press))
    dark = np.zeros((176, 132, 3), np.uint8) + np.array((10, 10, 15), np.uint8)
    rgb, a = straight(render(pose(lid, base, None, tilt, lid_open, yaw=yaw, roll=roll), W * z, H * z, CX * z, hinge * z, z, ss=SS,
                             decals=decals.make(cover, cover != "spray", lit), lcd=dark, sub=np.zeros((26, 92, 3), np.uint8) + 10, cover=cover))
    im = np.dstack([rgb, a]).clip(0, 255).round().astype(np.uint8)
    yy, xx = np.nonzero(im[..., 3])
    if not len(yy):
        return None             # wholly off the picture
    x0, x1, y0, y1 = xx.min(), xx.max() + 1, yy.min(), yy.max() + 1
    return int(x0 - CX * z), int(y0 - hinge * z), im[y0:y1, x0:x1]


def other_body(job):
    """One of the watch's or the radio's drawings, down to the lowest part of it that any of its places shows."""
    shell, cover, z, name, key = job
    art = OTHER[shell]
    press, lit = {None: ("", None), "left": ("L", None), "right": ("R", None), "up": ("U", 0), "down": ("D", 1)}[key]
    pitch, yaw, roll = art.PICS[name]
    hinge = min(h for n, h in art.SHOW.values() if n == name)
    none = Mesh()
    none.add(np.zeros((3, 3)), np.tile([0, 0, 1.], (3, 1)), np.array([[0, 1, 2]]), 0)
    rgb, a = straight(render(pose(art.build(press), none, None, 0, 0, yaw=yaw, roll=roll, pitch=pitch), W * z, H * z, CX * z, hinge * z, z, ss=SS,
                             decals=art.print_on(cover, lit), lcd=np.zeros((176, 132, 3), np.uint8) + np.array((10, 10, 15), np.uint8),
                             cover=cover, zplane=watch.ZLCD))
    im = np.dstack([rgb, a]).clip(0, 255).round().astype(np.uint8)
    yy, xx = np.nonzero(im[..., 3])
    x0, x1, y0, y1 = xx.min(), xx.max() + 1, yy.min(), yy.max() + 1
    assert x0 > 0 and y0 > 0 and x1 < W * z     # whole, but for what the bottom edge cuts
    return int(x0 - CX * z), int(y0 - hinge * z), im[y0:y1, x0:x1]


def charm(job):
    """A charm and its beads, hanging straight down without the cord, which the game draws."""
    kind, z = job
    V, N, T, I = strap(0, 0, .25, (-80, 6, 24), kind, link=CHARM_AT).arrays()
    keep = np.isin(I, [i for i in ID.values() if i != ID["cord"]])
    m, none = Mesh(), Mesh()
    m.add(V, N, T[keep], 0)
    m.I[-1] = I[keep]
    none.add(np.zeros((3, 3)), np.tile([0, 0, 1.], (3, 1)), np.array([[0, 1, 2]]), 0)
    im = render(pose(m, none, None, 0, 0), 60 * z, 100 * z, 110 * z, 8 * z, z, ss=SS)
    rgb, a = straight(im)
    a, have = a[..., 0], a[..., 0] > 0
    for _ in range(4):          # its colour carries on past its edge, so turning it brings in no dark fringe
        n, c = np.zeros_like(rgb), np.zeros(a.shape)
        for d in ((0, 1), (1, 0), (0, -1), (-1, 0)):
            h = np.roll(have, d, (0, 1))
            n += np.roll(rgb, d, (0, 1)) * h[..., None]
            c += h
        new = ~have & (c > 0)
        rgb[new] = n[new] / c[new][:, None]
        have = have | new
    im = np.dstack([rgb, a]).clip(0, 255).round().astype(np.uint8)
    yy, xx = np.nonzero(im[..., 3])
    return 0, 0, im[max(0, yy.min() - 2):yy.max() + 3, max(0, xx.min() - 2):xx.max() + 3]


# ---- the packs (dk_phone_art.h has the layout) ------------------------------------------------

def qoi(a):
    """The QOI format's chunks (qoiformat.org), with no header and no end marker."""
    out, seen, was, run = bytearray(), [(0, 0, 0, 0)] * 64, (0, 0, 0, 255), 0
    px = list(map(tuple, a.reshape(-1, 4).tolist()))
    for i, c in enumerate(px):
        if c == was:
            run += 1
            if run == 62 or i == len(px) - 1:
                out.append(0xC0 | run - 1)
                run = 0
            continue
        if run:
            out.append(0xC0 | run - 1)
            run = 0
        h = (c[0] * 3 + c[1] * 5 + c[2] * 7 + c[3] * 11) % 64
        if seen[h] == c:
            out.append(h)
        else:
            seen[h] = c
            if c[3] != was[3]:
                out += bytes((0xFF,) + c)
            else:
                r, g, b = (((c[k] - was[k] + 128) & 255) - 128 for k in range(3))
                if all(-2 <= v < 2 for v in (r, g, b)):
                    out.append(0x40 | (r + 2) << 4 | (g + 2) << 2 | b + 2)
                elif -32 <= g < 32 and -8 <= r - g < 8 and -8 <= b - g < 8:
                    out += bytes((0x80 | g + 32, (r - g + 8) << 4 | b - g + 8))
                else:
                    out += bytes((0xFE,) + c[:3])
        was = c
    return bytes(out)


def pack(z, pics):
    blob = [qoi(a) for _, _, _, a in pics]
    off, head = 8 + 28 * len(pics), struct.pack("<4sHH", b"EPH1", z, len(pics))
    for (name, x, y, a), b in zip(pics, blob):
        head += struct.pack("<12shhHHII", name.encode(), x, y, a.shape[1], a.shape[0], off, len(b))
        off += len(b)
    return head + b"".join(blob)


def unpack(p):
    """The pictures of a pack, to say how two that aren't the same differ."""
    out = {}
    for i in range(struct.unpack_from("<H", p, 6)[0]):
        name, x, y, w, h, off, n = struct.unpack_from("<12shhHHII", p, 8 + 28 * i)
        q, end, seen, c, px = off, off + n, [(0, 0, 0, 0)] * 64, (0, 0, 0, 255), []
        while q < end:
            b, k = p[q], 1
            q += 1
            if b == 0xFF: c = tuple(p[q:q + 4]); q += 4
            elif b == 0xFE: c = tuple(p[q:q + 3]) + c[3:]; q += 3
            elif b < 0x40: c = seen[b]
            elif b < 0x80: c = tuple((c[j] + (b >> s & 3) - 2) & 255 for j, s in enumerate((4, 2, 0))) + c[3:]
            elif b < 0xC0:
                g, d = (b & 63) - 32, p[q]
                q += 1
                c = ((c[0] + g + (d >> 4) - 8) & 255, (c[1] + g) & 255, (c[2] + g + (d & 15) - 8) & 255, c[3])
            else: k = (b & 63) + 1
            seen[(c[0] * 3 + c[1] * 5 + c[2] * 7 + c[3] * 11) % 64] = c
            px += [c] * k
        out[name.rstrip(b"\0").decode()] = x, y, np.array(px, np.uint8).reshape(h, w, 4)
    return out


# ---- dk_phone_geom.h ------------------------------------------------------------------------------

def geom():
    f = lambda v: repr(round(float(v), 5)) + "f"
    row = lambda v: "{ " + ", ".join(map(f, v)) + " }"
    names = [f"rise{i}" for i in range(4)] + ["peek"] + [f"flip{i}" for i in range(7)] + ["rest"] + [f"shut{i}" for i in range(6)]
    out = ""
    for name in names:
        hinge, tilt, lid_open, _, _ = POSE[name]
        G = turn(name)
        R, faces, corners = G @ rotx(np.radians(-lid_open)), [], []
        for box, depth, out_ward in ((LCD, 2.05, 1.), (SUB, -25.05, -1.)):
            x, y, w, h = box
            P = np.array([(x, y, depth), (x + w, y, depth), (x + w, y + h, depth), (x, y + h, depth)], float)
            if out_ward < 0:
                P = P[[3, 2, 1, 0]]     # seen from behind: its top is nearest the hinge
            V = P @ R.T
            k = F / (F - (V[:, 2] - 2.05))
            faces.append(int((R @ np.array([0, 0, out_ward]))[2] > .02))
            corners.append([(round(float(a), 2), round(float(b), 2), round(float(c), 5)) for a, b, c in zip(V[:, 0] * k, VPY + (V[:, 1] - VPY) * k, k)])
        v = (EYE + [0, .9, 0]) @ (G @ rotx(np.radians(tilt))).T
        k = F / (F - (v[2] - 2.05))
        cord = round(float(v[0] * k), 2), round(float(VPY + (v[1] - VPY) * k), 2), round(float(k), 4)
        quad = ["{ " + ", ".join(map(row, c)) + " }" if on else "{ { 0 } }" for on, c in zip(faces, corners)]
        out += (f'    {{ "{name}", {f(hinge)}, {f(lid_open)}, {faces[0]}, {faces[1]}, {int(55 < lid_open < 165)}, {row(cord)},\n'
                f"      {quad[0]},\n      {quad[1]} }},\n")
    for shell, art in OTHER.items():
        out += f"}};\n\nstatic const PhGeom k_ph_geom_{shell}[PH_D_COUNT] = {{\n"
        for name in names:
            pic, hinge = art.SHOW[name]
            G = watch.turned(pic, art.PICS)
            x, y, w, h = LCD
            V = np.array([(x, y, watch.ZLCD), (x + w, y, watch.ZLCD), (x + w, y + h, watch.ZLCD), (x, y + h, watch.ZLCD)], float) @ G.T
            k = F / (F - (V[:, 2] - watch.ZLCD))
            sc = [(round(float(a), 2), round(float(b), 2), round(float(c), 5)) for a, b, c in zip(V[:, 0] * k, VPY + (V[:, 1] - VPY) * k, k)]
            v = (art.EYE + [0, .9, 0]) @ G.T
            k = F / (F - (v[2] - watch.ZLCD))
            cord = round(float(v[0] * k), 2), round(float(VPY + (v[1] - VPY) * k), 2), round(float(k), 4)
            # lid: what the turn is worth to the charm's swing
            out += (f'    {{ "{pic}", {f(hinge)}, {f(art.swing(pic))}, 1, 0, 0, {row(cord)},\n'
                    f"      {{ {', '.join(map(row, sc))} }},\n      {{ {{ 0 }} }} }},\n")
    old = GEOM.read_text(encoding="utf-8")
    at, to = "static const PhGeom k_ph_geom[PH_D_COUNT] = {\n", "};\n\n/* The table for a shell"
    return old[:old.index(at) + len(at)] + out + old[old.index(to):]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("packs", nargs="*", help="such as phone-pearl-x2; all thirty by default")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--shots", type=pathlib.Path)
    a = ap.parse_args()
    every = [f"{s}-{c}-x{z}" for s in ("phone", *OTHER) for c in COVERS for z in (2, 3)]
    want = a.packs or every
    if set(want) - set(every):
        ap.error("the packs are " + " ".join(every))
    bad = 0
    g = geom()
    if a.check:
        ok = g == GEOM.read_text(encoding="utf-8")
        bad += not ok
        print("dk_phone_geom.h:", "the same" if ok else "DIFFERS")
    elif not a.packs:
        GEOM.write_text(g, encoding="utf-8", newline="\n")
    with Pool() as pool:
        for one in want:
            shell, cover, z = one[:5], one[6:-3], int(one[-1])
            jobs = [("rest", None)] + [("rest", k) for k in KEYS] + [(n, None) for n in (POSE if shell == "phone" else OTHER[shell].PICS) if n != "rest"]
            drawn = dict(zip(jobs, pool.map(*((body, [(cover, z, n, k) for n, k in jobs]) if shell == "phone" else (other_body, [(shell, cover, z, n, k) for n, k in jobs])), chunksize=1)))
            rx, ry, rest = drawn["rest", None]
            pics = []
            for (n, key), d in drawn.items():
                if not d:
                    continue
                x, y, im = d
                if key:         # a key going down is a small patch over the resting drawing
                    yy, xx = np.nonzero((im != rest).any(2))
                    x0, x1, y0, y1 = xx.min(), xx.max() + 1, yy.min(), yy.max() + 1
                    n, x, y, im = "key_" + key, rx + int(x0), ry + int(y0), im[y0:y1, x0:x1]
                    if shell != "phone":    # a side button's patch goes past the case: only what changed is in it
                        im = im.copy()
                        same = (im == rest[y0:y1, x0:x1]).all(2)
                        assert (im[~same][:, 3] == 255).all()
                        im[same & (im[..., 3] < 255), 3] = 0
                    else:
                        assert (im[..., 3] == 255).all()
                pics.append((n, x, y, im))
            for i, d in enumerate(pool.map(charm, [(k, z) for k in CHARMS]) if shell == "phone" else ()):
                pics.append((f"charm{i}", *d))
            if a.shots:
                (a.shots / one).mkdir(parents=True, exist_ok=True)
                for n, _, _, im in pics:
                    Image.fromarray(im).save(a.shots / one / f"{n}.png")
            data, path = pack(z, pics), ART / f"{one}.eph"
            if not a.check:
                path.write_bytes(data)
                print(f"{path.name}: {len(pics)} pictures, {len(data)} bytes")
                continue
            have = path.read_bytes()
            if data == have:
                print(f"{path.name}: the same, byte for byte ({len(pics)} pictures)")
                continue
            bad += 1
            old, new = unpack(have), unpack(data)
            print(f"{path.name}: DIFFERS")
            for n in sorted(set(old) | set(new)):
                if n not in old or n not in new: print(f"  {n}: only in", "the tree" if n in old else "what was made")
                elif old[n][:2] != new[n][:2] or old[n][2].shape != new[n][2].shape: print(f"  {n}: another size or place")
                elif (old[n][2] != new[n][2]).any():
                    d = np.abs(old[n][2].astype(int) - new[n][2]).max(2)
                    print(f"  {n}: {(d > 0).sum()} of {d.size} pixels, by {d.max()} at most")
    raise SystemExit(1 if bad else 0)


if __name__ == "__main__":
    main()
