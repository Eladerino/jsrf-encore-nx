<p align="center">
  <img src="docs/branding/jsrf-encore-banner.png" width="800" alt="JSRF Encore: Jet Set Radio Future for Nintendo Switch">
</p>

<p align="center">
  <a href="https://github.com/Eladerino/jsrf-encore-nx/releases/tag/v0.6.0"><b>Download v0.6.0</b></a> ·
  <a href="#install">Install</a> ·
  <a href="#features">Features</a> ·
  <a href="#jsrf-encore-v060">v0.6.0</a> ·
  <a href="#v070-in-development">v0.7.0 (in development)</a> ·
  <a href="docs/switch-port.md">Port notes</a> ·
  <a href="#credits">Credits</a>
</p>

**JSRF Encore** runs *Jet Set Radio Future* natively on a modded Nintendo
Switch. It is the Switch port of [JSRF Unleashed](https://github.com/JuMatt/JetSetRadioFuture-Unleashed)
by JuMatt, a static recompilation of the Xbox game, and everything here
builds on his work. It runs as a homebrew `.nro` under Atmosphère and uses
the files from your own copy of the game, the standalone US disc. No game
data is in this repository or in the downloads. This is an unofficial fan
project, not affiliated with or endorsed by SEGA or Smilebit; see the
[legal notice](#legal-notice).

Up to v0.5.7 the port was called JSRF Unleashed NX. An older install moves
itself over on the first launch, see [Coming from JSRF Unleashed NX](#coming-from-jsrf-unleashed-nx).

## Status

Encore v0.6.0 is an EXPERIMENTAL pre-release, and it is the newest download.
Work since then is in the source only; it is listed under
[v0.7.0 (in development)](#v070-in-development), and anything in Features marked *(new in v0.7.0)*
is not in that download.

It boots and plays on real hardware: logos, title, saving and loading,
character select and gameplay all work. The port aims at stock clocks
(CPU 1020 MHz, GPU 384 MHz handheld and 768 MHz docked). There is no
60 frames a second claim for v0.6.0. The last full measurement was
v0.5.5, where the heaviest route we measure, the 99th Street tower
patrol, ran at 36 to 38 frames a second; that number does not describe
v0.6.0. Nobody has played it from start to finish yet,
so expect bugs in later areas. Open issues and the testing setup are in the
[port notes](docs/switch-port.md) and the [testing notes](docs/switch-testing-notes.md).

## Features

- **Native on Switch.** The game's own code, recompiled to native code, on
  a Deko3D renderer built for the console's GPU. The game's shaders are
  compiled on the console from your own disc and kept on the SD card.
- **In-game menu.** Hold or tap Minus (or press L+R and Minus together) for
  seven pages: Display, Graphics, Controller, Cheats, Music, Developer and
  Info, with help text for the selected row. Choices are saved and survive
  restarts unless a row says it lasts one session.
- **Picture.** Widescreen stretch (on by default), true widescreen as an
  option, or the original 4:3. Wide culling is a separate option, off by
  default, and the extra scenery it draws costs performance.
  Internal resolution from 1x to 4x, anisotropic filtering,
  a frame rate counter, and optional CRT, vignette, anti-aliasing and
  sharpening filters, all off by default. Precise Depth and Smooth
  Cut-out Edges *(new in v0.7.0)* are two more options, both off by default.
- **Camera.** The right stick turns the game's own camera, on foot, on
  walls and on rails *(reworked in v0.7.0)*. Let go, and
  the view trails in behind you as you skate, or stays put, as you choose.
  Speed and both inverts are one set of values for the stick and, on
  Android, the swipe. **Camera Feel** can bring the camera nearer and
  lower. The Xbox's graffiti camera cuts are on by default.
  **Keep Out of Walls** *(experimental, off by default)* shifts or brings
  in the camera when a wall would cut into the edge of the picture, your
  own turns included. Half pipe, scene and graffiti cameras are left as
  they are.
- **Boost, held** *(new in v0.7.0, off by default)*. The Xbox takes ten
  spray cans for one three-second boost. Set **Boost** to Hold and it runs
  for as long as you hold the button, a can at a time at the same rate,
  from a single can up. The Deck HUD shows the cans left as one level; the
  Classic HUD's count goes down. **Cans From Tricks** adds a can for each
  trick landed on a rail, each trick chained in the air, or both.
- **Steering you can tune** *(new in v0.7.0, off by default)*. The original
  bends a whole jump by only about 30 degrees, and at full boost speed
  turns you about a fifth as sharply as skating. **Air Steering** and
  **Boost Steering** turn each one up in steps, to six times. Every skater
  keeps their own feel, since the steps multiply it.
- **Air dash** *(new in v0.7.0, off by default)*. Press boost in the air
  for a push the way you hold the stick, once a jump, and hold the button
  for a longer one. It has a short burst of the boost's own flames, blur
  and sound and takes no spray cans. With **Boost** on Hold, keep the button
  down and it turns into a boost when you land. Versus games and recorded
  runs keep the original for all of these.
- **Button remapping** *(new in v0.7.0)*. The Controller page's BUTTONS
  section sets each of the game's seven jobs (jump, boost dash, trick, turn
  round, camera, spray and pause) to one or two buttons: pick a row, press
  the button. A button that is already busy trades places, so nothing can be
  left without one, and RESET BUTTONS puts them all back. The game's own
  prompts are pictures of an Xbox pad and do not change. On a phone these
  rows are for a connected controller.
- **Cutscene skip** *(new in v0.7.0)*. Hold + during a cutscene to skip it,
  even one you have not seen yet; a small prompt at the bottom right shows
  the hold filling. A tap still does only what it did on the Xbox.
- **Change skater anywhere** *(new in v0.7.0)*. CHANGE SKATER on the
  Controller page opens the game's own Change Player page where you stand.
  It lists the skaters you have unlocked, and the area starts again with
  your pick where you were standing. Not in races, Test Runs or scenes.
- **Achievements** *(new in v0.7.0)*. Forty tracks on a mixtape, kept in a
  file beside your saves. Off until you turn them on.
- **Quick Start** *(new in v0.7.0)*. An option on the Controller page, off by
  default: Start or A hurries the graffiti warning before the title instead
  of waiting it out (from the next start).
- **Rumble** *(new in v0.7.0)*. The controller vibrates when the game asks,
  for as long as it asks (up to 10 seconds), as the Xbox pad did. The
  Controller page's RUMBLE row turns it off.
- **Music.** Play any track or whole DJ mix, set a soundtrack for each
  free-skate area, and add your own `.ADX` files in the `custom_tracks`
  folder. Each new song is named on screen: by a banner in v0.6.0, on the
  Deck HUD's tape since.
- **Mods folder** *(new in v0.7.0)*. Packs in `mods/` beside the game folder
  stand in for the game's own files, read-only, so graffiti and song packs
  need no change to your game folder. Song and graffiti packs have both
  worked on a Switch in development builds. See [docs/mods.md](docs/mods.md).
- **Cheats and map select.** Session-only effects are kept apart from map
  jumps that can affect your save. The 14 free-skate destinations follow
  JuMatt's 0.6.6 selector.
- **Your game, read at run time.** Fonts, textures and music all come from
  your own files. A single `.iso` of the disc works too: the first launch
  unpacks it.
- **Plain text settings.** `options.txt` beside the `.nro` holds every
  boot-time setting with a note on each line. Info > Reset All Settings puts
  everything back to the defaults without touching your save.

## JSRF Encore v0.6.0

v0.6.0 is an EXPERIMENTAL pre-release, from 17 December 2026. The work below
is in the v0.6.0 download unless a line says it is not. A hands on sitting
was not done for this pre-release, so the rows named NOT TESTED below are
exactly that, and no claim is made for them. Do not rename your working
`sdmc:/switch/jsrf-unleashed/` folder by hand; the first launch moves it.

In v0.6.0, with bounded hardware testing in development builds:

- **True widescreen.** Gameplay fills 16:9 with a wider view instead of a
  stretched picture, with the health, spray cans and boost display moved to
  the screen edges. The boost effect has been fixed so it covers the full
  width without seams. Stretch stays the default, and true widescreen
  is an option. Some scenes still need testing, including
  dialogue, split screen and versus.
- **Wide culling.** The option is built and off by default. Test captures
  show scenery at the far edges of the wider view that the game would
  otherwise skip, and that extra scenery costs performance. A stacked
  development build has had a bounded hardware pass for this option. That
  is not a performance claim.
- **A new HUD.** Deck is the new look: a cassette deck labelled SIDE B,
  with health along the tape, a spray can counter and boost lamps, plus a
  sprayed speed band. Deck is the default, and it
  is what resetting the settings returns to. Classic, the game's own
  display, is the other option. Those are the two HUD styles offered.
  Both have been captured on real hardware. In v0.6.0 the score, combo,
  trick, timer, race and soul pieces stay the game's own. Damage and low
  health, split screen and dialogue are NOT TESTED hands on in this
  pre-release. [ReJet](https://github.com/Rossybergg/ReJet) by Rossybergg
  set the bar for presentation here, and earlier HUD exploration in this
  project was heavily inspired by its Velocity and other HUD work. Full
  credit to ReJet for that inspiration. Deck is drawn from scratch in
  this project's own code, with its own lettering. No ReJet code, art,
  fonts or sprites are used.
  The mission's line stays up on a strip
  of tape above the area's name (**Show Mission**).

### Before and after

Each pair below is the same place and route in Shibuya Terminal, on
the same Switch, with the named setting as the change being shown. They
come from separate boots, so traffic and idle poses can vary. These are
development build captures, not captures of the exact v0.6.0 download,
and the frame rate counter is off. Nothing here is a performance claim.

**HUD.** Classic, the game's own display, then Deck (SIDE B). Health,
spray cans, speed band and boost are the new pieces; the rest stays the
game's.

<p>
  <img src="docs/images/encore-compare-hud-classic.jpg" width="49%" alt="Real hardware capture with the Classic HUD">
  <img src="docs/images/encore-compare-hud-bside.jpg" width="49%" alt="The same place with the Deck HUD, labelled SIDE B">
</p>

**Picture.** Original 4:3, stretched 16:9, then true widescreen, all
with Deck. True widescreen shows more at the sides instead of pulling
the picture wider. Stretch is still the default.

<p>
  <img src="docs/images/encore-compare-picture-43.jpg" width="49%" alt="Real hardware capture in the original 4:3 picture">
  <img src="docs/images/encore-compare-picture-stretch.jpg" width="49%" alt="The same place stretched to 16:9">
</p>

![The same place in true widescreen, with more scenery at the sides](docs/images/encore-compare-picture-truewide.jpg)

**Settings menu.** The same Display page in the Classic look, then
Graffiti. Graffiti art and fonts load at run time from your own copy of
the game.

<p>
  <img src="docs/images/encore-compare-menu-classic.jpg" width="49%" alt="The Display settings page in the Classic look">
  <img src="docs/images/encore-compare-menu-graffiti.jpg" width="49%" alt="The same Display settings page in the Graffiti look">
</p>

The paired layout here was prompted by how clearly
[ReJet](https://github.com/Rossybergg/ReJet) shows its own changes. The
words, captures and code on this page are this project's own.

More of v0.6.0, its limits, and what is not in it:

- **The Encore rename.** New name, icon and folder, with an automatic move
  from the old folder on first launch. The scripted end to end migration
  test passed on real hardware, including the real folder move, loading an
  existing save to the starting pad, and exact rollback.
- **A clock floor.** Some handheld boots start the GPU at 307 MHz
  instead of the stock 384 MHz and stay there. The floor, on by default,
  raises a below-stock clock back to stock; the floor itself never
  raises a clock above stock and never lowers one, so a sys-clk
  overclock is left alone. Set `clock_floor=0` in `options.txt` to turn
  it off. The registered clock gate is UNMET: in eight measured boots the
  GPU drew the low clock every time and the floor corrected it to stock,
  with no clean stock boot to compare against. Sleep and wake and docked
  play are NOT TESTED. This is not a performance claim.
- **Enemy camera with the graffiti camera off.** The fix is in this
  pre-release. In a Dec 19 hands-on run of a development build with the
  graffiti camera off,
  locking on to Rokkaku still worked, so turning the graffiti camera off
  no longer takes enemy lock-on with it.
- **The Graffiti settings menu.** The new menu look is in v0.6.0, using
  art and fonts loaded at run time from your own
  copy of the game. Classic remains an option. It has been captured on real
  hardware, all seven pages in both looks, and fixes for the scroll and
  popup issues found in that test have had a bounded hardware pass.
- **A clean missing game screen.** Missing and multiple game images now
  get a plain screen naming the folder to fix, tested on real hardware in
  a development build. A single wrong build is not covered yet.
- **Rumble.** A test build exists, but it has not passed the hardware and
  hands on tests it needs. It is not in v0.6.0.

<p>
  <img src="docs/images/encore-overlay-graffiti-display.jpg" width="49%" alt="Real hardware capture of the Graffiti settings menu Display page in a development build, over gameplay, with the frame rate counter off">
  <img src="docs/images/encore-overlay-graffiti-graphics.jpg" width="49%" alt="Real hardware capture of the Graffiti settings menu Graphics page in a development build, over gameplay, with the frame rate counter off">
</p>
<p>
  <img src="docs/images/encore-overlay-graffiti-controller.jpg" width="49%" alt="Real hardware capture of the Graffiti settings menu Controller page in a development build, over gameplay, with the frame rate counter off">
  <img src="docs/images/encore-overlay-graffiti-music.jpg" width="49%" alt="Real hardware capture of the Graffiti settings menu Music page in a development build, over gameplay, with the frame rate counter off">
</p>

*Real hardware captures from a development build, not the exact v0.6.0
download. Display, Graphics, Controller and Music in the Graffiti look,
over gameplay in the stretched picture, frame rate counter off. This
is not a performance claim.*

- **Performance.** Profiling is ongoing. There is no 60 frames a second
  claim here, and no performance number for v0.6.0 will be added without
  a verified stock clock measurement of the exact build.

Known issues being carried openly: the minimap can go stale or rotate
wrongly, and the rank column can appear late after a mission. Later areas
are still lightly tested.

NOT TESTED hands on in this pre-release: enemy lock, HUD damage, low
health and healing, true widescreen dialogue, letterbox cutscenes, the
trick name picture, split screen and versus, general feel, sleep and
wake, and docked play.

## v0.7.0 (in development)

This work is in the source. It is the next version after v0.6.0 and is not
released; v0.6.9, the name this section had, is part of it. Build it from
your own disc. Treat it as untested on a Switch unless a line says
otherwise. What was tried on a phone, and what was not, is under
[Android test builds](#android-test-builds).

- **Boost, steering and air dash**, each off by default: see
  [Features](#features).
- **A shorter menu.** The Music page is one short page, the camera has one
  section of rows, and the help is trimmed throughout.
- **The Garage freeze** is fixed: the game and the sound chip could lose
  step over which sounds were playing.
- **Deck HUD.** The tape's label shows the song playing (TAPE LABEL and SHOW
  TRACK NAMES), and reads SIDE B until a song is named. Deck names the area
  you are in, bottom left (SHOW LOCATION). It also draws its own score,
  combo, trick count, graffiti soul popup and area tag count and, in races,
  the timer, place and lap.
- **Flip phone**, off by default (Graphics page). A 2002 flip phone in the
  bottom left corner: Up on the D-pad opens it and the game carries on.
  It plays songs, sets and your own tracks with shuffle, shows the area's
  map with you, the souls and the spots left, changes skater without the
  game's change screen, and picks the graffiti design for each size from
  pictures of them. Four covers and four charms. On Android it stands
  beside the on-screen stick and works by touch.
  In the Garage it shows the Garage's own map, and says to ask Roboy for a
  change of skater.
- **Change graffiti** from the phone, the game's designs you have unlocked
  and your own saved ones. A pick shows once the game next loads its
  graffiti (save and reload, or the next chapter).
- **Graffiti counter logo.** The counter's tile shows the marker's own
  shape, read from its picture, and keeps its ring when no picture gives a
  usable shape.
- **Mods folder**, for graffiti and song packs. Both kinds have worked on a
  Switch in development builds. See [docs/mods.md](docs/mods.md).
- **WIDE MENUS**, off by default: in true widescreen the pause, loading,
  result and title screens are laid out for the wide screen. They have been
  looked over on a phone, and not yet on a Switch.
- **Save backups on Android.** Each start can copy the saves and imported
  tags into a `save-backups` folder, keeping the newest five.
- **While the menu is open** the game can pause, and the music can play at
  full, at half or not at all.
- **More to set.** Brightness, volume, field of view, stick feel, camera
  speed and 3D sound for headphones.
- **Your own songs and tags on Android.** Pick `.adx` files or a zip, name
  each song, and take songs back out again. Read the known issue with
  REMOVE CUSTOM TRACK [below](#android-test-builds) first.
- **Song names.** A text file beside a custom or replaced track gives its
  title and artist; without one the file or pack name is shown.
- **More cheats, all for one session.** NO DAMAGE, FULL HEALTH, FULL SPRAY
  CANS, RESTART TO TITLE, four position slots, and UNLOCK ALL STAGES, which
  blocks saving until you load a save.
- **Picture options, off by default.** PRECISE DEPTH keeps depth as 32-bit
  floating point, so distant windows and signs should stop flickering
  against their walls. SMOOTH CUT-OUT EDGES removes the dark outline leaves
  and fences can show above 1x.
- **TURNS KEPT OUT OF WALLS**, experimental and off by default: the right
  stick turns the game's own camera, so the game's wall test applies to
  every turn.
- **QUICK START**, off by default: hurry past the graffiti warning.
- **Sound.** One-shot sounds play to their last sample, and a sound command
  no longer overwrites one that is still being handled. Both fixes come from
  JSRF-PC. Every finished voice is now reported to the game in turn, which
  ends a freeze where the game waited forever for one of them.
- **Android source.** The Android tree is on the main branch: Encore's menu
  and Deck HUD, touch controls with a layout editor, and pictures turned
  into graffiti. You build it from your own disc
  ([launcher/android](launcher/android/README.md)). There is no Encore APK
  to download.

### Android test builds

The work for v0.7.0 has been tried out in a run of Android test builds,
0.2.28 to 0.2.37 and then 0.7.0-test (22 to 25 December 2026). The 0.2
numbers are their own count, separate from the release numbers. The [changelog](CHANGELOG.md)
says what each one changed and what was checked. Each was installed on one
phone and played by hand. They are not releases and are not offered for
download.

Run on a phone: the flip phone with its songs, covers, charms, map and
skater change (0.2.34 and 0.2.35), WIDE MENUS, the custom songs and tags,
the save backups and the button rows.

New in 0.2.36, first run on a phone in a short session on 25 December:
the sound freeze fix, the counter logo from its picture, the phone's map
from edge to edge, the street names in CLOSER, the GRAFFITI pictures and
your saved designs in its lists. A long session has not been played yet.

New in 0.7.0-test, which ran on a phone on 25 December with the player's
checks passing: the shorter menu, the
camera rows, held boost with cans from rail tricks, the first air steering
and dash, the mission's line, the phone in the Garage, and the Garage
freeze fix, which held through a long session.

Not in any build yet: steps for the steering, boost steering, cans from
air tricks, the longer dash and Camera Feel on the Touch page. They have
only been through tests on a computer.

NOT TESTED in these builds:

- **The Switch.** The same source was only compile checked for it. None of
  these builds has run on a console, so sleep and wake and docked play are
  untested too.
- **Split screen and versus**, on any platform.
- **The Mac.** Encore's source has been packaged for a first Mac build, made
  on your own Mac from your own disc, but it has not been run on one yet.
  The Encore menu and the Deck HUD are not on the Mac: it shows the game's
  own HUD and keeps its settings in the menu bar.
- **Each achievement.** They unlock in play, but nobody has gone through all
  forty against what each one asks for.
- **A full playthrough**, and speed. There is no frame rate claim for these
  builds.

The three known issues of 0.2.33 are fixed in the source since 0.2.34:
REMOVE CUSTOM TRACK backs up only the track's own files and checks the free
space first, REMOVE IMPORTED TAG reads the tags the game really saves, and
the true widescreen rules follow WIDE MENUS. The phone's map names and design
pictures have had one short run so far.

## Install

You need a Switch running Atmosphère with title takeover, and the
standalone US *Jet Set Radio Future* disc.

1. Download `jsrf-encore-v0.6.0.zip` from the
   [v0.6.0 release](https://github.com/Eladerino/jsrf-encore-nx/releases/tag/v0.6.0).
   It is marked as a pre-release, so GitHub's "Latest" label still points at
   v0.5.7, from before the rename.
2. Extract it at the root of the SD card. It makes the folder
   `sdmc:/switch/jsrf-encore/` with `jsrf-encore.nro`, `options.txt`,
   `READ-ME-FIRST.txt`, the licence files and an empty `game/` folder.
3. Put your game files in `game/`: either the extracted disc (`default.xbe`
   and `Media/`) or a single `.iso`. With an `.iso`, leave a few GB free on
   the card; the first launch takes a few minutes while it unpacks.
4. Launch through title takeover: hold R while starting any installed game,
   then pick JSRF Encore in the homebrew menu. Applet mode (the Album) does
   not give homebrew enough memory, and the game says so on screen.

Saves live in `save/` beside the `.nro`; copy that folder to
back them up.

### Updating

Updating means replacing the NRO, unless a release changed other shipped
files and its notes say so. Copy the new `jsrf-encore.nro` over the old one.
Your settings, saves and `options.txt` stay as they are. Extracting the
whole zip again also works, but it replaces `options.txt` with the release
defaults, so keep a copy if you changed it.

### Coming from JSRF Unleashed NX

Up to v0.5.7 the folder was `sdmc:/switch/jsrf-unleashed/` and the file was
`jsrf-unleashed.nro`. Extract the new release as above and launch
`jsrf-encore.nro`. On that first launch it moves your saves, settings,
`options.txt`, custom tracks and game files into `sdmc:/switch/jsrf-encore/`.

- Nothing is overwritten. If the new folder already has a file of the same
  name, the old one stays where it is.
- Your own `options.txt` wins over the fresh one from the zip, which is kept
  as `options-release-default.txt`.
- `.nro` files are never moved. You can delete the old
  `jsrf-unleashed.nro` once the new one runs.
- The old folder gets a `MOVED-TO-JSRF-ENCORE.txt` note listing anything
  that stayed behind. If a move is cut short, the next launch finishes it.

## Settings

The in-game menu's choices are kept in the `settings` file beside the
`.nro`. `options.txt` holds the boot-time settings in plain text, with a
note on every line, and ships at the recommended defaults: render scale 1x,
4x anisotropic filtering, the 60 fps cap, post-processing and every
diagnostic off. Render scale above 1x is the setting that costs the most.
The port is tuned for stock clocks, so overclocking is not needed; if you
choose to, it is at your own risk.

## Reporting bugs

Open an [issue](https://github.com/Eladerino/jsrf-encore-nx/issues) with the
run's log attached. The log is off by default: set `log=1` in
`options.txt`, play up to the problem, and attach
`sdmc:/switch/jsrf-encore/Logs/last-run.log` (the run before it is kept as
`previous-run.log`).

## Building from source

[`tools/switch/build.sh`](tools/switch/build.sh) does the whole build on
Linux or WSL2: it installs devkitPro if it is missing, recompiles your own
disc image or extracted folder, checks that it is the standalone US build,
builds the engine and lays out a folder ready for `sdmc:/switch/jsrf-encore/`.
The generated code, the game files and the built `.nro` stay on your
machine and must never be added to this repository.

On a Mac, [`tools/macos/build.sh`](tools/macos/build.sh) makes the app from
your own disc the same way; [docs/mac.md](docs/mac.md) has the steps. It has
not been run on a Mac yet.

- To match the shipped generated code exactly, run passes 1 to 3 of the
  [regen chain](tools/regen/README.md) over `port/recomp/gen` after the
  recompile step. `SKIP_RECOMP=1` then reuses it for engine-only rebuilds.
- [`tools/switch/prof.sh`](tools/switch/prof.sh) turns a log's profile into
  a per-function breakdown against the build's `.elf`.
- [`tools/switch-spike`](tools/switch-spike/README.md) tests the Switch
  guest-memory layer on the console with no game files, and on Linux with
  `tools/switch-spike/host/run.sh`.

The Switch code is `port/switch/` (launch check, SD card layout, options,
logging, crash report) and `src/platform/switch_mem.c`, plus `__SWITCH__`
branches in the shared code. Where the Switch build differs from the
desktop defaults, the difference is a runtime option.


## Credits

JSRF Encore stands on other people's work. [NOTICE](NOTICE) has the licence
and the files for each part, and [CONTRIBUTORS.md](CONTRIBUTORS.md) has the
people behind the recompilation toolkit.

### What it is built on

- **JuMatt**, creator of [JSRF Unleashed](https://github.com/JuMatt/JetSetRadioFuture-Unleashed),
  the project this port is a fork of. The free-skate map names and mission
  IDs follow its [0.6.6 selector](https://github.com/JuMatt/JetSetRadioFuture-Unleashed/commit/df1af3d0c01fd93800876183f73976ad4aa92e29).
- **Ned Heller (sp00nz)**, creator of [xboxrecomp](https://github.com/sp00nznet/xboxrecomp),
  the static recompilation toolkit underneath it all, and its contributors
  **NoRain211**, **DarthSidious666** and **Diamond Lewis (dplewis)**. Its
  documentation is in [docs/xboxrecomp-toolkit.md](docs/xboxrecomp-toolkit.md).
- **The [xemu](https://xemu.app) project**: espes, Jannik Vogel and Matt
  Borgerson, whose NV2A and MCPX APU hardware models the graphics and the
  sound rest on.
- **skeammer**, whose [jsrf-nx](https://github.com/skeammer/jsrf-nx) is the
  basis of the Deko3D renderer, its command executor and its shader packs,
  of the passes that make the recompiled code faster (`tools/regen`), and
  of the performance reports. Used with his permission. The stretch view's
  approach came from it too. His own credits name **Jlancaster94**, who
  tested it on hardware, **antoxa2584x**, whose
  [nfsu2-sw](https://github.com/antoxa2584x/nfsu2-sw) it began from, and
  **andeecollard**, whose [jsrf-recomp](https://github.com/andeecollard/jsrf-recomp)
  it generates its code with.

### Code ported from other projects

- **spriteice**, [JSRF-PC](https://github.com/spriteice/JSRF-PC): the
  in-game menu's design and first code, the graffiti camera option, the
  follow camera's wall test, the double-release fix for loading, two sound
  fixes, the widescreen menus, the order the graphics queue reports back in
  and the recompiler changes that lift the game from a clean disc.
  Several of the speed fixes that came through JSRF Unleashed are theirs too.
- **Miggas**, [JSRF-Recomp](https://github.com/Miggas/JSRF-Recomp): the code
  that moves the HUD to the edges in true widescreen, the Pentium III's
  `rcpss` and `rsqrtss` results, bit for bit, and the finding behind the
  brake sparks.
- **Marice**: the fixes for a hang where the picture stopped for good, found
  while working on a separate port of the project
  ([JSRF Unleashed #46](https://github.com/JuMatt/JetSetRadioFuture-Unleashed/pull/46)).
- **centollOS**, [SwitchWakerHD](https://github.com/centollOS/SwitchWakerHD):
  the debug server core and the Dear ImGui Deko3D backend.
- **Dan (dguillot-gh)**, [Phantom Tracks](https://github.com/dguillot-gh/phantom-tracks):
  the design of the Android build's touch controls, from its `DsPad.java`.
  That covers the layout editor (drag to move, pinch or Smaller and Bigger
  to size, Hide / show, Reset all, Done, a layout for each way the phone is
  held), the Touch page's opacity, size, swap sides and vibration, and the
  joystick's floating type, size, push distance, dead zone, speed curve,
  follow and hide. Used with his permission; the code is JSRF Encore's own.
  The Android menu's side panel follows Phantom Tracks' too.

### Ideas and research

No code from these projects is in Encore.

- **Rossybergg**, [ReJet](https://github.com/Rossybergg/ReJet), whose menu
  and HUD presentation, including Velocity, set the bar here. Earlier HUD
  exploration in this project was heavily inspired by that work, and it
  inspired the direction Encore is taking. Deck is drawn from scratch in
  this project's own code, with its own lettering and no ReJet code, art,
  fonts or sprites, but the inspiration is direct and the credit is
  Rossybergg's. ReJet's research notes are also where several of the HUD's
  numbers, the wall-tested camera turn, the way the cutscene skip works and
  the measurements behind Precise Depth come from.
- **[Jet2Decomp](https://github.com/2Jet2Set/Jet2Decomp)** by 2Jet2Set and
  **[jsrf-decomp](https://github.com/andrewnakas/jsrf-decomp)** by
  andrewnakas, two decompilations of the game, for how some of its data is
  laid out, including what changing skater anywhere needs.
- **[FrightWorks](https://github.com/FrightWorks/FrightWorks-no100f)** by
  Loneranger419 and its contributors, for the way pressing a button sets it
  on the Controller page.
- **[Shadow-nx](https://github.com/FurryLilManChild/Shadow-nx)** by
  FurryLilManChild, for the ideas behind the clock floor, the build stamp
  and some of the log's diagnostics.
- **neodoso**, the JSRF Graffiti Tool, and **chrisderwahre**, the JSRF Song
  Mod Tool, for the file layouts the [mods folder](docs/mods.md) uses.
- **Fabian Giesen**, for the texture unswizzling technique, and **Yann
  Collet**, whose xxHash is the approach behind the desktop texture check.
- **[Cxbx-Reloaded](https://github.com/Cxbx-Reloaded/Cxbx-Reloaded)** and
  **xboxdevwiki**, hardware and kernel references.

### Libraries and tools

- [Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut, with Sean
  Barrett's stb libraries inside it, which draws the menu.
- [deko3d](https://github.com/devkitPro/deko3d) and
  [UAM](https://github.com/devkitPro/uam) by fincs, the Switch's graphics
  library and shader compiler. UAM is built on the
  [Mesa](https://www.mesa3d.org) project's work.
- [devkitPro](https://devkitpro.org) and [libnx](https://github.com/switchbrew/libnx)
  by the Switchbrew authors, the toolchain and library the Switch build is
  made with.
- [SMAA](https://github.com/iryoku/smaa) by Jorge Jimenez, Jose I.
  Echevarria, Belen Masia, Fernando Navarro and Diego Gutierrez, the
  anti-aliasing filter.
- [SDL](https://www.libsdl.org) and [libepoxy](https://github.com/anholt/libepoxy)
  in the desktop and mobile builds, [Capstone](https://www.capstone-engine.org)
  in the recompiler, and Martin Storsjö's
  [msvc-wine](https://github.com/mstorsjo/msvc-wine) and
  [llvm-mingw](https://github.com/mstorsjo/llvm-mingw).

### Art and lettering

- The button pictures on the Controller page are from
  Input Prompts by [**Kenney**](https://kenney.nl)
  (CC0).
- The JSRF Encore banner and `.nro` icon are our own drawings, lettered in
  [Sedgwick Ave Display](https://github.com/googlefonts/sedgwickave) by the
  Sedgwick Ave Project Authors and Inter (both OFL), with sources in
  [`docs/branding/`](docs/branding/README.md).
- The title lettering in the upstream banner (`docs/images/banner.png`) is
  [Nise JSRF](https://www.dafont.com/nisejsrf.font), a free font by **Yoyo**.

### People

- **Hise**, the Brazilian Portuguese translation.
- **Woronokin**, **illutrator**, **maxmimikphone-cmyk** and **Marouanbou**,
  whose bug reports, logs and patience on the
  [issues page](https://github.com/Eladerino/jsrf-encore-nx/issues?q=is%3Aissue)
  led to fixes for crashes on loading a save, the victory animation, enemy
  lock-on, the version shown and true widescreen.
- **Claude**, an AI coding collaborator on this port, including the Deck
  HUD work and the Side B cassette icon and banner.
- **Smilebit and SEGA**, who made the game.

If your work is here and you are not, or a line is wrong, please
[open an issue](https://github.com/Eladerino/jsrf-encore-nx/issues) and it
will be put right.

## License

JSRF Encore is a fork. The program as a whole is distributed
under the GNU General Public License, version 3 only (GPL-3.0-only;
[LICENSE](LICENSE)). Individual parts keep their own licences. Code that
came from JSRF Unleashed and xboxrecomp was
published under MIT and keeps that notice
([LICENSES/MIT-xboxrecomp.txt](LICENSES/MIT-xboxrecomp.txt)); the MCPX
audio-processor and NV2A code extracted from xemu stays LGPL-2.1-or-later. See
[NOTICE](NOTICE) for every third-party part and its licence.

## Legal notice

The releases contain the engine: the runtime (the kernel layer and the
graphics and audio hardware models) and the game's own code, machine-translated
to native code. They contain **no game data**: no textures, models, music,
video or text. They do nothing without the files from your own copy of the
game. This repository holds no game code at all; that is generated on your
machine from your own disc. It is the same approach as
[Ship of Harkinian](https://github.com/HarbourMasters/Shipwright) and
[Zelda 64: Recompiled](https://github.com/Zelda64Recomp/Zelda64Recomp).

*Jet Set Radio Future* is © SEGA. This is an unofficial fan project, not
affiliated with or endorsed by SEGA. If you represent a rights holder and have
a concern, please open an issue.

## AI assistance

This project is developed with help from AI coding tools. Testing limits
for a release are named on this page and in its release notes.
