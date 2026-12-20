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
  `<stock name>.txt`, names the song for the NOW PLAYING banner and the Deck
  tape: the title on the first line, the artist on the second (optional),
  UTF-8. Without one, the pack's folder name is shown, never the stock
  song's name. A `.txt` beside a track in `custom_tracks` names it the same
  way; without one its file name is shown.

A pack can only replace a file the game already opens. A new file under a
new name is not found, because the game asks for its files by name and
folder listings are not redirected.

## Still to prove on a Switch

- Removing the pack puts the stock files back after a relaunch.
- Launch time with a large pack.

## Credits

The file layouts above come from two community tools for the original game,
whose authors documented them in code: the JSRF Graffiti Tool by neodoso
(GPL-3.0) and the JSRF Song Mod Tool by chrisderwahre (MIT). Encore's mods
folder contains no code from either.
