# The mods folder

Status: built and tested on a desktop host (`tests/mods_folder`). On a
Switch, in development builds, a song pack has played in place of the stock
song, and a graffiti pack has shown in the graffiti list and on a wall the
right way round, the right
way up and in the right colours.

JSRF Encore reads mod packs from a `mods` folder beside the game folder. On
the Switch that is `sdmc:/switch/jsrf-encore/mods/`. The first launch makes
the folder and leaves a `README.txt` in it.

## How it works

- Each folder directly inside `mods` is one pack. A pack holds files laid
  out like the game folder: `mods/My Graffiti/Media/Mark/TEX/grf_0_1.prs`
  stands in for `game/Media/Mark/TEX/grf_0_1.prs`.
- When the game opens a file in the game folder to read it, or asks for its
  size and times by path, a pack's copy is used instead.
- Only reads are redirected. A pack's file is always opened read-only, even
  when the game asks to write, as the disc it stands for could not be
  written either. Opens that create or truncate a file, deletes, folder
  listings and everything under the save folder behave as before. The game
  folder is never changed.
- Packs are read once, at launch, into a table in memory, so a lookup costs
  no file system call. A pack added or removed counts from the next launch.
- Packs apply in name order, ignoring case. When two packs carry the same
  file, the later name wins and the run log says so. A `Media` folder put
  straight into `mods` without a pack counts as a pack that every named pack
  beats.
- The game keeps copies of its character, stage, mission, object, event and
  menu files on its cache drive (`save/Cache`), and reads the copy once there
  is one. At launch Encore deletes the copies of the files that packs carry,
  or carried at the last launch, so the game reads the pack's file, or the
  stock one again, and makes its copy afresh. `save/mods-carried.txt` lists
  what was carried. Nothing else in the save folder is touched.
- Names starting with a dot are skipped, file or folder, so macOS `._` files
  on the SD card do nothing.
- Matching ignores case, as the console's own file system does.
- The run log lists every file a pack replaces, in lines that start with
  `[MODS]`, and each redirected open.

## What packs can carry

Anything the game opens by name from its own folder. The two that Encore
Studio builds:

- **Graffiti.** `Media/Mark/TEX/grf_<size>_<n>.prs` (the texture, DXT3, no
  mipmaps, with the 128-byte DDS header removed) and the matching `.grf`
  (a TGA preview). Size 0 and 1 are 128x128, 2 is 384x256, 3 is 512x256
  and 4 is 1024x256.
- **Songs.** `Media/Z_ADX/BGM/<stock name>.adx`, a CRI ADX file under the
  name of the stock song it replaces. A plain text file beside it,
  `<stock name>.txt`, names the song on the Deck HUD's
  tape: the title on the first line, the artist on the second (optional),
  UTF-8. Without one, the pack's folder name is shown, never the stock
  song's name. A `.txt` beside a track in `custom_tracks` names it the same
  way, and wins over Encore Studio's `titles.txt`; with neither, its file name
  is shown. On Android the MUSIC page's ADD CUSTOM TRACKS and NAME CUSTOM
  TRACKS write these files.
  A song loops only when its ADX header carries loop points, so convert with
  them set (VGAudio encodes ADX and writes them); without them it plays once.

A pack can only replace a file the game already opens. A new file under a
new name is not found, because the game asks for its files by name and
folder listings are not redirected.

## Adding your own graffiti (the graffiti-import folder)

Separate from packs: `mods/graffiti-import/` holds EGT1 tag containers,
one per tag, and Encore's importer turns each into a real graffiti save
with the game's own save and signature machinery. On Android, the
overlay's GRAFFITI page (ADD GRAFFITI) writes them there from pictures
picked on the phone; on a computer, Encore Studio's "Add as my own tag"
writes the same containers. The import runs when the game starts and
again each time the Garage graffiti list opens, so a tag added while the
game runs joins the list with no relaunch. A ledger beside the settings
file records each imported container's hash, so nothing is imported
twice; taking a tag back out is the game's own graffiti editor's job.
The game caps graffiti saves at 280 in all, from every source.

The EGT1 container, in order:

| Offset | Size | What |
| --- | --- | --- |
| 0 | 4 | the letters `EGT1` |
| 4 | 2 | version, little-endian, 1 |
| 6 | 1 | size class: 0 SS, 1 S, 2 M, 3 L, 4 XL |
| 7 | 1 | reserved, 0 |
| 8 | 2 | canvas width, little-endian |
| 10 | 2 | canvas height, little-endian |
| 12 | 1 | name length N (0 to 64), then N bytes of UTF-8 name |
| 12+N | 4 | payload length, little-endian |
| 16+N | payload | the canvas as DXT3 (BC2), row-major blocks, no header |
| end | 32 | SHA-256 of the payload |

The canvas is fixed by the class: SS and S are 128x128, M is 384x256, L
is 512x256, XL is 1024x256, so the payload length is fixed per class
too. The picture sits inside the canvas with transparent margins,
never cropped or stretched. The name is the tag's display name as its
maker chose it; the game names the save itself (GRAFFITInnn), so the
importer keeps the name only as part of the container. Encore's
importer signs saves with the game's own signature functions under
Encore's key, which is all zeros, so an imported tag's save verifies
under Encore, not under the original game.

## Still to prove on a Switch

- Removing the pack puts the stock files back after a relaunch.
- Launch time with a large pack.
- A pack for a file the game had already copied to its cache drive, such as a
  character's (`Media/Player/Beat.bin`), and the stock file after it is gone.

## Credits

The file layouts above come from two community tools for the original game,
whose authors documented them in code: the JSRF Graffiti Tool by neodoso
(GPL-3.0) and the JSRF Song Mod Tool by chrisderwahre (MIT). Encore's mods
folder contains no code from either.
