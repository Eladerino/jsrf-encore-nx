"""JSRF Encore branding in the Remade HUD palette (dk_hudkit.c C_* values):
the Side B cassette icon on a halftone ground, and the README banner.
Original drawing; lettering converted to outlines from OFL fonts."""
import sys, math
from fontTools.ttLib import TTFont
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.boundsPen import BoundsPen

# Usage: make_branding.py <font-dir> <out-dir>
# <font-dir> holds SedgwickAveDisplay-Regular.ttf, Inter-BlackItalic.ttf and
# Inter-Medium.otf (all OFL, from Google Fonts / rsms.me/inter).
from fontTools.ttLib.removeOverlaps import removeOverlaps

FONT_DIR = sys.argv[1]; OUT = sys.argv[2]

def load(name):
    f = TTFont(f"{FONT_DIR}/{name}")
    if "glyf" in f:
        removeOverlaps(f)  # overlapping contours render as holes once outlined
    return f

SEDG = load("SedgwickAveDisplay-Regular.ttf")
INTER_BI = load("Inter-BlackItalic.ttf")
INTER_M = load("Inter-Medium.otf")

INK = "#0c0c12"; WHITE = "#f8f8f2"; STRIP = "#0a0a0e"; EMPTY = "#3a3c46"; DIM = "#60626c"
YEL_T, YEL_B = "#ffe646", "#f6ac00"; CYA_T, CYA_B = "#7ceeff", "#10ace2"

def text(font, s, x, y, size, anchor="start", track=0.0, shear=0.0):
    """Outline path for s, baseline at y. Returns (d, width, top, bottom)."""
    gs = font.getGlyphSet(); cmap = font.getBestCmap(); upm = font["head"].unitsPerEm
    hm = font["hmtx"]; sc = size / upm
    names = [cmap[ord(c)] for c in s]
    w = sum(hm[n][0] for n in names) * sc + track * (len(s) - 1)
    if anchor == "middle": x -= w / 2
    elif anchor == "end": x -= w
    pen = SVGPathPen(gs, ntos=lambda v: f"{v:.2f}")
    bp = BoundsPen(gs); top, bot = 1e9, -1e9
    cx = x
    for n in names:
        tp = TransformPen(pen, (sc, 0, shear * sc, -sc, cx, y))
        gs[n].draw(tp)
        bp.init() if hasattr(bp, "init") else None
        b = BoundsPen(gs); gs[n].draw(b)
        if b.bounds:
            top = min(top, y - b.bounds[3] * sc); bot = max(bot, y - b.bounds[1] * sc)
        cx += hm[n][0] * sc + track
    return pen.getCommands(), w, top, bot

def defs(prefix):
    p = prefix
    return f'''<defs>
 <linearGradient id="{p}yel" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{YEL_T}"/><stop offset="1" stop-color="{YEL_B}"/></linearGradient>
 <linearGradient id="{p}cya" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{CYA_T}"/><stop offset="1" stop-color="{CYA_B}"/></linearGradient>
 <linearGradient id="{p}plate" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#282834"/><stop offset="1" stop-color="#16161e"/></linearGradient>
 <linearGradient id="{p}bg" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#22232c"/><stop offset="1" stop-color="#0c0c11"/></linearGradient>
 <pattern id="{p}stripes" width="18" height="18" patternUnits="userSpaceOnUse" patternTransform="rotate(-30)"><rect width="6" height="18" fill="#ffffff" fill-opacity=".035"/></pattern>
</defs>'''

def label_strip(x, y, w, h, word, size, p):
    """The HUD's black label strip: leaning, corner cut, ink keyline, three cyan bars, white word."""
    lean = h * 0.25; cut = h * 0.35
    pts = [(x + lean, y), (x + w, y), (x + w - lean, y + h - cut), (x + w - lean - cut, y + h), (x, y + h)]
    pp = " ".join(f"{a:.1f},{b:.1f}" for a, b in pts)
    out = [f'<polygon points="{pp}" fill="#000" fill-opacity=".43" transform="translate(3 4)"/>',
           f'<polygon points="{pp}" fill="{STRIP}" stroke="{INK}" stroke-width="{max(3, h*0.12):.1f}" stroke-linejoin="round"/>']
    bw = h * 0.12; bx = x + lean + h * 0.12
    for i in range(3):
        bh = h * (0.34 + 0.14 * i)
        out.append(f'<rect x="{bx + i*bw*1.7:.1f}" y="{y + h*0.5 - bh/2:.1f}" width="{bw:.1f}" height="{bh:.1f}" fill="url(#{p}cya)" transform="skewX(-14)" transform-origin="{bx:.1f} {y+h/2:.1f}"/>')
    d, tw, _, _ = text(INTER_BI, word, bx + 3 * bw * 1.7 + h * 0.18, y + h * 0.5 + size * 0.36, size)
    out.append(f'<path d="{d}" fill="{WHITE}"/>')
    return "\n".join(out), tw

def drip(x, y, w, h, fill, g=0.0):
    """Encore's one paint drip (the HUD kit's hk_drip, same profile): it grows
    out of the edge at y, wide at a curved shoulder, thinning down a neck to a
    round bead. x is its left edge as before; g grows it all round, so the same
    call with g draws its ink keyline. Draw the keyline before the shape it
    hangs from and the paint after, and the two read as one."""
    w = w * 1.2; cx = x + w / 2.4; n = 14
    ry = 0.76 * w; y0 = y - 0.45 * w; yb = y + h - ry
    side = []
    for i in range(n + 1):
        t = i / n
        if t < 0.22:
            q = 1 - t / 0.22; half = w * (0.48 + 1.05 * q * q)
        else:
            q = (t - 0.22) / 0.78; half = w * (0.48 - 0.22 * q + 0.36 * q ** 3)
        side.append((half + g, y0 - (g if i == 0 else 0) + (yb - y0) * t))
    pts = [(cx - a, b) for a, b in side] + [(cx + a, b) for a, b in reversed(side)]
    pp = " ".join(f"{a:.1f},{b:.1f}" for a, b in pts)
    return (f'<polygon points="{pp}" fill="{fill}"/>'
            f'<ellipse cx="{cx:.1f}" cy="{yb:.1f}" rx="{0.66 * w + g:.1f}" ry="{ry + g:.1f}" fill="{fill}"/>')

def drip_fill(fill, t=1.0):
    """The paint a drip carries: the shape's own colour where the drip leaves
    it, t of the way down the shape's gradient, so there is no seam where a
    gradient fill would restart at the drip's own top."""
    def mixh(a, b):
        a = [int(a[i:i + 2], 16) for i in (1, 3, 5)]; b = [int(b[i:i + 2], 16) for i in (1, 3, 5)]
        t2 = max(0.0, min(1.0, t))
        return "#" + "".join(f"{round(x + (y - x) * t2):02x}" for x, y in zip(a, b))
    if fill.endswith("yel)"): return mixh(YEL_T, YEL_B)
    if fill.endswith("cya)"): return mixh(CYA_T, CYA_B)
    return fill

def tag(cx, base, size, p, rot=-8, extrude=None, fill=None, keyline=None, dl=1.0):
    """Encore as the handstyle tag: shadow, cyan extrude, yellow face, ink keyline, drips."""
    fill = fill or f"url(#{p}yel)"; k = keyline or size * 0.065; e = extrude or size * 0.055
    d, w, top, bot = text(SEDG, "Encore", cx, base, size, anchor="middle", track=-size * 0.02)
    x0 = cx - w / 2
    runs = ((0.10, 0.55, 0.050), (0.36, 0.34, 0.040), (0.62, 0.70, 0.052), (0.86, 0.30, 0.036))
    ink = [drip(x0 + w * fx, base - size * 0.14, size * fw, size * fl * dl, INK, k / 2) for fx, fl, fw in runs]
    paint = [drip(x0 + w * fx, base - size * 0.14, size * fw, size * fl * dl,
                  drip_fill(fill, (base - size * 0.14 - size * fw * 0.6 - top) / max(1.0, bot - top))) for fx, fl, fw in runs]
    g = [f'<g transform="rotate({rot} {cx:.1f} {base:.1f})">', *ink,
         f'<path d="{d}" fill="#000" fill-opacity=".43" stroke="#000" stroke-opacity=".43" stroke-width="{k:.1f}" stroke-linejoin="round" transform="translate({e*1.6:.1f} {e*1.9:.1f})"/>',
         f'<path d="{d}" fill="url(#{p}cya)" stroke="{INK}" stroke-width="{k:.1f}" stroke-linejoin="round" transform="translate({e:.1f} {e:.1f})"/>',
         f'<path d="{d}" fill="none" stroke="{INK}" stroke-width="{k:.1f}" stroke-linejoin="round"/>',
         f'<path d="{d}" fill="{fill}"/>', *paint,
         '</g>']
    return "\n".join(g), w

def band(x, y, w, h, fill, rot, seed=1):
    """A sprayed band with ragged ends and drips, like the HUD's focused row."""
    import random; r = random.Random(seed)
    pts = [(x, y + h * 0.15)]
    for i in range(1, 12): pts.append((x + w * i / 12, y + r.uniform(-1, 1) * h * 0.08))
    pts.append((x + w, y + h * 0.1)); pts.append((x + w - h * 0.1, y + h))
    for i in range(11, 0, -1): pts.append((x + w * i / 12, y + h + r.uniform(-1, 1) * h * 0.08))
    pp = " ".join(f"{a:.1f},{b:.1f}" for a, b in pts)
    runs = [(x + w * r.uniform(0.1, 0.9), h * r.uniform(0.35, 0.8)) for i in range(5)]
    out = [f'<g transform="rotate({rot} {x+w/2:.1f} {y+h/2:.1f})">']
    ink_at = len(out)
    out.append(f'<polygon points="{pp}" fill="{fill}" stroke="{INK}" stroke-width="{h*0.07:.1f}" stroke-linejoin="round"/>')
    ys = [b for _, b in pts]; y_top, y_bot = min(ys), max(ys)
    edge = sorted((a, b) for a, b in pts if b > y + h * 0.5)
    def foot(dx):  # the band's ragged bottom edge at dx, so each drip leaves from the paint itself
        for (a0, b0), (a1, b1) in zip(edge, edge[1:]):
            if a0 <= dx <= a1: return b0 + (b1 - b0) * (dx - a0) / max(1e-6, a1 - a0)
        return y + h
    runs = [(dx, dl, foot(dx + h * 0.09 * 0.5)) for dx, dl in runs]
    out[ink_at:ink_at] = [drip(dx, fy - h * 0.02, h * 0.09, dl, INK, h * 0.035) for dx, dl, fy in runs]
    out += [drip(dx, fy - h * 0.02, h * 0.09, dl, drip_fill(fill, (fy - h * 0.06 - y_top) / (y_bot - y_top))) for dx, dl, fy in runs]
    out.append("</g>")
    return "\n".join(out)

def mist(points, fill=WHITE):
    return "".join(f'<circle cx="{a}" cy="{b}" r="{c}" fill="{fill}"/>' for a, b, c in points)

def bg(w, h, p, rx=0):
    return (f'<clipPath id="{p}card"><rect width="{w}" height="{h}" rx="{rx}"/></clipPath><g clip-path="url(#{p}card)">'
            f'<rect width="{w}" height="{h}" fill="url(#{p}bg)"/><rect width="{w}" height="{h}" fill="url(#{p}stripes)"/>')

def icon_tag(p="t"):
    t, _ = tag(128, 150, 84, p)
    ls, _ = label_strip(18, 26, 104, 34, "JSRF", 21, p)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 256 256">{defs(p)}{bg(256,256,p)}'
            f'{band(-20, 168, 300, 30, f"url(#{p}cya)", -8, seed=3)}{t}{ls}'
            f'{mist([(212,42,4),(228,58,2.6),(201,60,2),(236,36,1.6)])}</g></svg>')

def cassette(p, cx=128, cy=130, s=1.0, rot=-6):
    def S(v): return v * s
    x0, y0 = cx - S(106), cy - S(76)
    o = [f'<g transform="rotate({rot} {cx} {cy})">',
         f'<rect x="{x0+S(5):.1f}" y="{y0+S(7):.1f}" width="{S(212):.1f}" height="{S(152):.1f}" rx="{S(16):.1f}" fill="#000" fill-opacity=".43"/>',
         f'<rect x="{x0:.1f}" y="{y0:.1f}" width="{S(212):.1f}" height="{S(152):.1f}" rx="{S(16):.1f}" fill="url(#{p}plate)" stroke="{INK}" stroke-width="{S(6):.1f}"/>']
    lx, ly, lw, lh = x0 + S(14), y0 + S(12), S(184), S(78)
    cut = S(18)
    o.append(f'<polygon points="{lx:.1f},{ly:.1f} {lx+lw-cut:.1f},{ly:.1f} {lx+lw:.1f},{ly+cut:.1f} {lx+lw:.1f},{ly+lh:.1f} {lx:.1f},{ly+lh:.1f}" fill="url(#{p}yel)" stroke="{INK}" stroke-width="{S(4):.1f}" stroke-linejoin="round"/>')
    ls, _ = label_strip(lx + S(4), ly + S(4), S(112), S(27), "JSRF", S(19), p)
    o.append(ls)
    d, w, _, _ = text(SEDG, "Encore", lx + lw / 2 + S(4), ly + S(70), S(40), anchor="middle", track=-S(1))
    o.append(f'<path d="{d}" fill="{INK}"/>')
    # window, tape and reels
    wx, wy = cx - S(44), y0 + S(98)
    o.append(f'<rect x="{wx:.1f}" y="{wy:.1f}" width="{S(88):.1f}" height="{S(30):.1f}" rx="{S(6):.1f}" fill="{STRIP}" stroke="{INK}" stroke-width="{S(3):.1f}"/>')
    o.append(f'<rect x="{wx+S(8):.1f}" y="{wy+S(10):.1f}" width="{S(72):.1f}" height="{S(10):.1f}" fill="#3a2a22"/>')
    for rx_ in (cx - S(54), cx + S(54)):
        ry = wy + S(15)
        o.append(f'<circle cx="{rx_:.1f}" cy="{ry:.1f}" r="{S(21):.1f}" fill="{WHITE}" stroke="{INK}" stroke-width="{S(4):.1f}"/>')
        o.append(f'<circle cx="{rx_:.1f}" cy="{ry:.1f}" r="{S(10):.1f}" fill="url(#{p}cya)" stroke="{INK}" stroke-width="{S(3):.1f}"/>')
        for k in range(6):
            a = k * math.pi / 3
            o.append(f'<rect x="{rx_-S(1.6):.1f}" y="{ry-S(10):.1f}" width="{S(3.2):.1f}" height="{S(5):.1f}" fill="{INK}" transform="rotate({math.degrees(a):.0f} {rx_:.1f} {ry:.1f})"/>')
    o.append(f'<path d="M{cx-S(64):.1f} {y0+S(152):.1f} L{cx-S(52):.1f} {y0+S(136):.1f} H{cx+S(52):.1f} L{cx+S(64):.1f} {y0+S(152):.1f} Z" fill="#22232c" stroke="{INK}" stroke-width="{S(4):.1f}" stroke-linejoin="round"/>')
    for sx, sy in ((x0 + S(10), y0 + S(140)), (x0 + S(202), y0 + S(140)), (x0 + S(10), y0 + S(100)), (x0 + S(202), y0 + S(100))):
        o.append(f'<circle cx="{sx:.1f}" cy="{sy:.1f}" r="{S(3.5):.1f}" fill="{DIM}" stroke="{INK}" stroke-width="{S(1.5):.1f}"/>')
    o.append("</g>")
    return "\n".join(o)

def icon_sideb(p="b"):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 256 256">{defs(p)}{bg(256,256,p)}'
            f'{band(-30, 70, 320, 70, f"url(#{p}yel)", -14, seed=7)}{band(-20, 196, 300, 26, f"url(#{p}cya)", -6, seed=9)}'
            f'{cassette(p, 128, 132, 0.98)}{mist([(26,30,4),(40,20,2.6),(18,46,2),(230,226,3),(242,212,2)])}</g></svg>')

def banner_tag(p="n"):
    W, H = 1600, 440
    t, tw = tag(540, 258, 236, p, rot=-6, dl=0.42)
    ls, _ = label_strip(96, 70, 250, 74, "JSRF", 46, p)
    d1, w1, _, _ = text(INTER_BI, "JET SET RADIO FUTURE FOR NINTENDO SWITCH", 110, 362, 30, track=1)
    d2, w2, _, _ = text(INTER_M, "A fan-made port, built on JuMatt's JSRF Unleashed", 112, 404, 24)
    icon = icon_tag("ni").replace('<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 256 256">', "").replace("</svg>", "")
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">{defs(p)}{bg(W,H,p,28)}'
            f'{band(-40, 250, 1080, 40, f"url(#{p}cya)", -3, seed=11)}{t}{ls}'
            f'<path d="{d1}" fill="none" stroke="{INK}" stroke-width="5" stroke-linejoin="round"/><path d="{d1}" fill="{WHITE}"/>'
            f'<path d="{d2}" fill="#b9bdcc"/>'
            f'<g transform="translate(1188 60) rotate(4 160 160) scale(1.25)"><rect x="-6" y="-6" width="268" height="268" rx="22" fill="#000" fill-opacity=".43" transform="translate(6 8)"/>'
            f'<rect x="-6" y="-6" width="268" height="268" rx="22" fill="{INK}"/><clipPath id="niclip"><rect width="256" height="256" rx="16"/></clipPath><g clip-path="url(#niclip)">{icon}</g></g>'
            f'{mist([(1120,80,6),(1146,104,4),(1100,112,3),(1160,70,2.5)])}</g></svg>')


# ---- Banner proposals around the halftone Side B icon ----
def halftone(w, h, color, step=11, rmax=3.4, flip=False):
    out = []
    for yi, y in enumerate(range(0, h + 8, step)):
        for x in range(0, w + 8, step):
            ox = step / 2 if yi % 2 else 0
            t = ((w - x) if flip else x) / w * 0.75 + y / h * 0.25
            r = rmax * (1 - t) + 0.35
            out.append(f'<circle cx="{x+ox:.1f}" cy="{y}" r="{r:.2f}" fill="{color}"/>')
    return "".join(out)

def ground(W, H, p, rx, fill=None, dots="#3a3c46", flip=False):
    f = fill or f"url(#{p}bg)"
    return (f'<clipPath id="{p}card"><rect width="{W}" height="{H}" rx="{rx}"/></clipPath><g clip-path="url(#{p}card)">'
            f'<rect width="{W}" height="{H}" fill="{f}"/>{halftone(W, H, dots, step=14, rmax=4.4, flip=flip)}')

BANDS = lambda p: f'{band(-30, 70, 320, 70, f"url(#{p}yel)", -14, seed=7)}{band(-20, 196, 300, 26, f"url(#{p}cya)", -6, seed=9)}'
def icon_halftone(p="h"):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 256 256">{defs(p)}'
            f'<clipPath id="{p}card"><rect width="256" height="256"/></clipPath><g clip-path="url(#{p}card)">'
            f'<rect width="256" height="256" fill="url(#{p}bg)"/>{halftone(256, 256, "#3a3c46")}'
            f'{BANDS(p)}{cassette(p, 128, 132, 0.98)}{mist([(26,30,4),(40,20,2.6),(18,46,2),(230,226,3),(242,212,2)])}</g></svg>')

def inner(svg): return svg.split('viewBox="0 0 256 256">', 1)[1].rsplit("</svg>", 1)[0]

def tagline(x, y1, y2, size1=30, size2=24, anchor="start"):
    d1, _, _, _ = text(INTER_BI, "JET SET RADIO FUTURE FOR NINTENDO SWITCH", x, y1, size1, anchor=anchor, track=1)
    d2, _, _, _ = text(INTER_M, "A fan-made port, built on JuMatt's JSRF Unleashed", x, y2, size2, anchor=anchor)
    return (f'<path d="{d1}" fill="none" stroke="{INK}" stroke-width="5" stroke-linejoin="round"/><path d="{d1}" fill="{WHITE}"/>'
            f'<path d="{d2}" fill="#b9bdcc"/>')

def icon_card(p, x, y, scale, rot):
    ic = inner(icon_halftone(p + "i"))
    return (f'<g transform="translate({x} {y}) rotate({rot} 128 128) scale({scale})">'
            f'<rect x="-6" y="-6" width="268" height="268" rx="22" fill="#000" fill-opacity=".43" transform="translate(6 8)"/>'
            f'<rect x="-6" y="-6" width="268" height="268" rx="22" fill="{INK}"/>'
            f'<clipPath id="{p}clip"><rect width="256" height="256" rx="16"/></clipPath><g clip-path="url(#{p}clip)">{ic}</g></g>')

W, H = 1600, 440
def head(p): return f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">{defs(p)}'

def banner_a(p="ba"):
    # A: the current layout on halftone: JSRF strip + wildstyle Encore left, icon card right.
    t, _ = tag(540, 258, 236, p, rot=-6, dl=0.42)
    ls, _ = label_strip(96, 70, 250, 74, "JSRF", 46, p)
    return (head(p) + ground(W, H, p, 28) + band(-40, 250, 1080, 40, f"url(#{p}cya)", -3, seed=11) + t + ls
            + tagline(110, 362, 404) + icon_card(p, 1188, 60, 1.25, 4)
            + mist([(1120,80,6),(1146,104,4),(1100,112,3),(1160,70,2.5)]) + "</g></svg>")

def banner_b(p="bb"):
    # B: big cassette as the hero on the right edge; JSRF + Encore lettering left; bands run through.
    t, _ = tag(470, 250, 210, p, rot=-6, dl=0.38)
    ls, _ = label_strip(96, 64, 250, 74, "JSRF", 46, p)
    return (head(p) + ground(W, H, p, 28, flip=True)
            + band(-60, 120, 1800, 90, f"url(#{p}yel)", -5, seed=21) + band(-60, 300, 1800, 34, f"url(#{p}cya)", -3, seed=23)
            + cassette(p, 1240, 220, 2.05, -8) + t + ls + tagline(110, 368, 408)
            + mist([(1460,40,6),(1490,66,4),(1430,58,3),(60,410,4),(84,396,2.5)]) + "</g></svg>")

def banner_c(p="bc"):
    # C: centred: cassette in the middle, JSRF strip above, tagline under; bands frame it.
    ls, _ = label_strip(590, 22, 420, 62, "JSRF ENCORE", 34, p)
    d1, _, _, _ = text(INTER_BI, "JET SET RADIO FUTURE FOR NINTENDO SWITCH", 800, 392, 28, anchor="middle", track=1)
    d2, _, _, _ = text(INTER_M, "A fan-made port, built on JuMatt's JSRF Unleashed", 800, 426, 22, anchor="middle")
    return (head(p) + ground(W, H, p, 28)
            + band(-60, 150, 1800, 70, f"url(#{p}yel)", -4, seed=31) + band(-60, 262, 1800, 28, f"url(#{p}cya)", -2, seed=33)
            + cassette(p, 800, 212, 1.32, -4) + ls
            + f'<path d="{d1}" fill="none" stroke="{INK}" stroke-width="5" stroke-linejoin="round"/><path d="{d1}" fill="{WHITE}"/><path d="{d2}" fill="#b9bdcc"/>'
            + mist([(120,60,5),(150,84,3),(1480,380,5),(1452,360,3)]) + "</g></svg>")

def banner_d(p="bd"):
    # D: yellow ground with ink halftone, ink lettering; the icon card on the right.
    t, _ = tag(540, 258, 236, p, rot=-6, dl=0.42, fill=WHITE)
    ls, _ = label_strip(96, 70, 250, 74, "JSRF", 46, p)
    d1, _, _, _ = text(INTER_BI, "JET SET RADIO FUTURE FOR NINTENDO SWITCH", 110, 362, 30, track=1)
    d2, _, _, _ = text(INTER_M, "A fan-made port, built on JuMatt's JSRF Unleashed", 112, 404, 24)
    return (head(p) + ground(W, H, p, 28, fill=f"url(#{p}yel)", dots="#e09a00")
            + band(-40, 250, 1080, 40, f"url(#{p}cya)", -3, seed=11) + t + ls
            + f'<path d="{d1}" fill="{INK}"/><path d="{d2}" fill="#3a2a10"/>'
            + icon_card(p, 1188, 60, 1.25, 4) + "</g></svg>")

for name, fn in (("jsrf-encore-icon", icon_halftone), ("jsrf-encore-banner", banner_b)):
    open(f"{OUT}/{name}.svg", "w").write(fn())
print("written")
