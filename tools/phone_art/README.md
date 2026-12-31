# The Encore phone's art

These files draw the flip phone and its other shells, the watch and the radio
box, and make their thirty picture packs, `src/nv2a_dk/phone/*.eph`, and the tables of where the displays sit,
`src/nv2a_dk/dk_phone_geom.h`. They are what to change to change the
phone's looks; the packs are only their output.

    python3 -m pip install numpy Pillow numba
    python3 tools/phone_art/make_packs.py --check       # is the tree what these make?
    python3 tools/phone_art/make_packs.py               # make all thirty and the header
    python3 tools/phone_art/make_packs.py --shots out phone-pearl-x3     # one pack, and its drawings as PNGs

All thirty take some minutes. The game's build doesn't run any of this.

| File | What is in it |
| --- | --- |
| `model.py` | The phone and the charms: every outline and size, in phone pixels |
| `watch.py` | The watch: its outlines, what is printed on it and how it tips up |
| `radio.py` | The radio box: the same for it |
| `shade.py` | The covers' colours, the light, the flat shading and the camera |
| `decals.py` | What is printed and painted on: key legends, the maker's label, the spray |
| `letters.py` | The block capitals, as strokes (the HUD kit's, `dk_hudkit.c`) |
| `mesh.py` | Solids from outlines, the renderer and the ink lines |
| `make_packs.py` | The drawings the game needs (`POSE`), the packs and the header |
| `font/` | Eleven kana of M PLUS 1p Bold, for the small letters on the keys |

What the phone's displays show is not here: that is drawn as it runs, by
`src/nv2a_dk/dk_phone_lcd.c`.

The watch only tips on its way up and down, and the radio box only turns, so
their packs hold four drawings, each shown at several heights, and one for
each key held. Their charms are the ones in the phone's packs.

On 25 December 2026 `--check` gave the phone's packs byte for byte, with
Python 3, numpy 2.5.3, Pillow 13.0.0 and numba 0.68.1 on x86-64. Another
processor or version can round an edge pixel the other way; `--check` then
says which drawings differ, in how many pixels and by how much.

## Where it comes from

Everything here was drawn for JSRF Encore, as numbers and strokes. The
scripts open one outside file, the font. Nothing comes from a game's files,
a screenshot, a photograph or another artist's work, and the phone is not a
copy of a real model.

`font/mplus1p-bold-keys.ttf` is M PLUS 1p Bold (Copyright 2016 The M+
Project Authors) cut down to the kana on the keys, under the SIL Open Font
License 1.1 (`LICENSES/OFL-MPLUS1p.txt`). It came from the npm package
`@fontsource/m-plus-1p` 5.3.1. The rest of this folder has the project's
own licence, GPL-3.0-only.
