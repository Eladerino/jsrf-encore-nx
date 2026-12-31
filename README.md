<p align="center">
  <img src="docs/branding/jsrf-encore-banner.png" width="800" alt="JSRF Encore: Jet Set Radio Future for Nintendo Switch">
</p>


<p align="center">
  <a href="https://github.com/Eladerino/jsrf-encore-nx/releases/tag/v0.7.0"><b>Download v0.7.0</b></a> ·
  <a href="#install">Install</a> ·
  <a href="#features">Features</a> ·
  <a href="#what-is-new-in-v070">What is new in v0.7.0</a> ·
  <a href="docs/switch-port.md">Port notes</a> ·
  <a href="#credits">Credits</a>
</p>


**JSRF Encore** runs *Jet Set Radio Future* natively on a modded Nintendo
Switch, and on Android phones. It is the Switch port of [JSRF Unleashed](https://github.com/JuMatt/JetSetRadioFuture-Unleashed)
by JuMatt, a static recompilation of the Xbox game, and everything here
builds on his work. On the Switch it runs as a homebrew `.nro` under
Atmosphère. Both builds use the files from your own copy of the game, the
standalone US disc. No game data is in this repository or in the downloads.

This is an unofficial fan project, not affiliated with or endorsed by SEGA
or Smilebit; see the [legal notice](#legal-notice).

Up to v0.5.7 the port was called JSRF Unleashed NX. An older install moves
itself over on the first launch, see [Coming from JSRF Unleashed NX](#coming-from-jsrf-unleashed-nx).

<a id="status" name="status"></a><img src="docs/branding/headers/A-status.png" width="520" alt="Status">

Encore v0.7.0 is the current release. It takes in everything that was
gathered for v0.6.9, which never came out on its own.

Testing state, stated plainly:

- **Android** is the tested platform for this release. The 0.7.0 feature
  set was played by hand on a phone through the test builds, the final
  feature build passed that testing, and a long session closed out the
  Garage freeze described below.
- **Switch** builds of this exact source are compile verified only. The
  project's test console is out of action, so v0.7.0 has not run on a
  Switch. Treat the Switch build as untested: it should behave like the
  Android build, since the game code is the same, but nobody has played
  it on the console. Sleep and wake and docked play are untested.
- There is no frame rate claim for v0.7.0 on any platform, and no
  performance claim of any kind.
- Nobody has played it from start to finish yet, so expect bugs in later
  areas. Open issues and the testing setup are in the
  [port notes](docs/switch-port.md) and the [testing notes](docs/switch-testing-notes.md).

<a id="features" name="features"></a><img src="docs/branding/headers/A-features.png" width="520" alt="Features">

### The basics

- **Native, from your own disc.** The game's own code, recompiled to
  native code. On Switch, a Deko3D renderer built for the console's GPU;
  the game's shaders are compiled on the console from your own disc and
  kept on the SD card. Fonts, textures and music all come from your own
  files at run time. A single `.iso` of the disc works too: the first
  launch unpacks it.
- **In-game menu.** Hold or tap Minus (or press L+R and Minus together).
  Pages: Display, Graphics, Controller, Cheats, Music, Developer and
  Info, with help text for the selected row. Choices are saved and
  survive restarts unless a row says it lasts one session. The Music
  page is one page: Play, Custom Tracks, Sound, District Soundtracks
  and Help.

### Presentation

- **Picture.** Widescreen stretch (on by default), true widescreen as an
  option, or the original 4:3. Wide culling is a separate option, off by
  default, and the extra scenery it draws costs performance. Internal
  resolution from 1x to 4x, anisotropic filtering, a frame rate counter,
  and optional CRT, vignette, anti-aliasing and sharpening filters, all
  off by default. Precise Depth and Smooth Cut-out Edges are two more
  options, both off by default. **Wide Menus** (off by default) lays the
  pause, loading, result and title screens out for the wide screen in
  true widescreen.
- **HUD, two styles.** Deck, a cassette deck labelled SIDE B, with health
  along the tape, a spray can counter shown as a level, boost lamps, a
  sprayed speed band, its own score, combo and trick count, the graffiti
  soul popup, the area tag count, and race timer, place and lap. Classic
  is the game's own display. Those are the two HUD styles offered. The
  mission's line stays up on a strip of tape above the area's name
  (Show Mission). Deck names the area you are in, bottom left
  (Show Location), and its tape label shows the song playing.

### Camera and movement

- **Camera, one section.** The right stick turns the game's own camera,
  on foot, on walls and on rails. Turn the Camera is On, Look Only or
  Off. When You Let Go is Back As You Skate, where the view trails in
  behind you as you move, or Stays Put. **Camera Feel** is Original or
  Close, nearer and lower. Speed and both inverts are one set of values
  for the stick and, on Android, the swipe, and Camera Feel is settable
  from the Touch page as well, the same value as on the Controller page.
  The Xbox's graffiti camera cuts are on by default. **Keep Out of
  Walls** (experimental, off by default) shifts or brings in the camera
  when a wall would cut into the edge of the picture, your own turns
  included. Half pipe, scene and graffiti cameras are left as they are.
- **Boost, classic or held.** The Xbox takes ten spray cans for one
  three-second boost; that stays the default (Boost: Classic). Set
  **Boost** to Hold and it runs for as long as you hold the button, a
  can at a time at the same rate, from a single can up. The Deck HUD
  shows the cans left as one level while it drains; the Classic HUD's
  count goes down.
- **Steering you can tune.** Air Steering and Boost Steering, each at
  Original by default and each in steps: Original, 1.5x, 2x, 2.5x, 3x,
  4x, 5x, 6x. The original bends a whole jump by only about 30 degrees, and at
  full boost speed turns you about a fifth as sharply as skating, so 5x
  boost steering is about skating's turn. Every skater keeps their own
  feel, since the steps multiply the skater's own value: the roster's
  air turn comes in five grades, and the steps keep their proportions.
- **Air dash**, on its own On/Off row. Press boost in the air for a push
  the way you hold the stick, once a jump: 34 frames, the first 8 at
  full speed, then an ease out, and holding the button adds up to 20
  more frames. It has a short burst of the boost's own flames, blur and
  sound and takes no spray cans. With Boost on Hold, keep the button
  down and it turns into a boost when you land.
- **Cans from tricks.** Off, Rails, Air or Both, with Boost on Hold. A
  can for each trick you do during a grind, for each one you chain in
  midair, or for both. A can earned this way plays the game's own can
  sound and flashes the count on the Deck HUD. Known gaps: in some
  areas, Shibuya Terminal among them, tricks during a grind earn
  nothing, and landing on a rail earns a can, which it isn't meant to.
  Versus games and recorded runs keep the original rules for boost,
  steering, the dash and the cans.

### Phone, music and extras

- **Encore Phone.** A 2002 flip phone in the bottom left corner, or
  wherever you slide it across the screen, off by default (Graphics page). Up on the D-pad opens it and the game carries
  on. It plays songs, sets and your own tracks with shuffle, shows the
  area's map with you, the souls and the spots left, changes skater
  without the game's change screen, and picks the graffiti design for
  each size from pictures of them. Five covers and four charms, and SHELL
  in its SETUP makes it a watch or a radio box, which were Marouanbou's
  ideas. On
  Android it starts beside the on-screen stick and works by touch. In
  the Garage it shows the Garage's own map, and says to ask Roboy for a
  change of skater.
- **Achievements.** Forty tracks on a mixtape, kept in a file beside
  your saves. Off until you turn them on. Pressing X on a card returns
  to the menu.
- **Graffiti, yours included.** Change graffiti from the phone or the
  menu: the game's designs you have unlocked and your own saved ones.
  Import your own designs into `mods/graffiti-import/`; the game signs
  them itself. A pick goes straight onto the walls, on the tags of that
  size you've already sprayed too (after 0.7.0; in 0.7.0 it shows once
  the game next loads its graffiti). The graffiti counter's tile
  shows the marker's own shape, read from its picture, with the count of
  spots done against the total.
- **Music, yours included.** Play any track or whole DJ mix, set a
  soundtrack for each free-skate area, and add your own `.ADX` files in
  the `custom_tracks` folder. Each new song is named on the Deck HUD's
  tape. On Android you can pick `.adx` files or a zip, name each song,
  and take songs back out again.
- **Volume mixer** (after 0.7.0). Music, effects and voices each have a
  volume of their own, so the shouting in the street can go down and the
  music can stay up.
- **Mods folder.** Packs in `mods/` beside the game folder stand in for
  the game's own files, read-only, so graffiti and song packs need no
  change to your game folder. See [docs/mods.md](docs/mods.md).

### Controls and saves

- **Button remapping.** The Controller page's Buttons section sets each
  of the game's seven jobs (jump, boost dash, trick, turn round,
  camera, spray and pause) to one or two buttons: pick a row, press the
  button. A button that is already busy trades places, so nothing can
  be left without one, and Reset Buttons puts them all back. The game's
  own prompts are pictures of an Xbox pad and do not change. On a phone
  these rows are for a connected controller.
- **Cutscene skip.** Hold + during a cutscene to skip it, even one you
  have not seen yet; a small prompt at the bottom right shows the hold
  filling. A tap still does only what it did on the Xbox.
- **Change skater anywhere.** Change Skater on the Controller page
  opens the game's own Change Player page where you stand. It lists the
  skaters you have unlocked, and the area starts again with your pick
  where you were standing. Not in races, Test Runs or scenes.
- **Rumble.** The controller vibrates when the game asks, for as long
  as it asks (up to 10 seconds), as the Xbox pad did. The Controller
  page's Rumble row turns it off, and it follows the game's own
  Vibration setting.
- **Quick Start** (off by default). Start or A hurries the graffiti
  warning before the title instead of waiting it out (from the next
  start).
- **Cheats and map select.** Session-only effects are kept apart from
  map jumps that can affect your save. The 14 free-skate destinations
  follow JuMatt's 0.6.6 selector. More cheats, all for one session: No
  Damage, Full Health, Full Spray Cans, Restart to Title, four position
  slots, and Unlock All Stages, which blocks saving until you load a
  save.
- **Plain text settings.** `options.txt` beside the `.nro` holds every
  boot-time setting with a note on each line. Info, Reset All Settings
  puts everything back to the defaults without touching your save.
- **Save backups on Android.** Each start can copy the saves and
  imported tags into a `save-backups` folder, keeping the newest five.

<a id="what-is-new-in-v070" name="what-is-new-in-v070"></a><img src="docs/branding/headers/A-what-is-new-in-v070.png" width="520" alt="What is new in v0.7.0">

Everything gathered for v0.6.9 is in this release, with the steering and
dash work finished on top:

- **Steering, dash and cans:** steering steps for air and boost; an air
  dash that lasts longer, eases out and goes on while you hold the button;
  cans from air tricks as well as rail tricks; and Camera Feel on the
  Touch page.
- **Boost on Hold**, with the Deck HUD's can level, and cans from tricks.
- **The Encore Phone**: music with shuffle, the area map, skater change,
  graffiti picks from pictures, covers and charms, and the Garage's own
  map.
- **One page for Music**, one camera section, and shorter help throughout
  the menu.
- **Deck HUD finished out**: its own score, combo, trick count, soul
  popup, tag count and race pieces, the tape label naming the song, and
  the area name.
- **Achievements**, forty tracks on a mixtape.
- **Wide Menus** for true widescreen.
- **Button remapping, cutscene skip, change skater anywhere, rumble and
  Quick Start.**
- **Sound fixes.** One-shot sounds play to their last sample. Every
  finished voice is reported to the game in turn.
- **The Garage freeze is fixed.** Sound commands sent while the sound
  chip was reporting a finished voice waited in a queue, and the game's
  list of voices and the chip's fell out of step; the chip's list looped
  on itself and the game waited forever. Commands now run as they
  arrive. Three phone test builds froze in the Garage; the fixed build
  was then played hard in the Garage in a long session, over 191,000
  frames presented, with no freeze and the sound accounting balanced to
  the last voice.
- **A build gate.** The build now stops when the generated game code was
  made without its yield points, a mistake that had Load Game hang in
  one test build. The freeze report also runs on a thread of its own,
  so a stuck game can still say where it stuck.

<a id="pictures" name="pictures"></a><img src="docs/branding/headers/A-pictures.png" width="520" alt="Pictures">

Each pair below is the same place and route in Shibuya Terminal, on the
same Switch, with the named setting as the change being shown. They come
from separate boots, so traffic and idle poses can vary. These are
development build captures, not captures of the exact v0.7.0 download,
and the frame rate counter is off. Nothing here is a performance claim.

**HUD.** Classic, the game's own display, then Deck (SIDE B). Health,
spray cans, speed band and boost are the new pieces; the rest stays the
game's.

<table>
  <tr>
    <th align="center">CLASSIC</th>
    <th align="center">DECK</th>
  </tr>
  <tr>
    <td><img src="docs/images/encore-compare-hud-classic.jpg" width="100%" alt="Real hardware capture with the Classic HUD"></td>
    <td><strong>CAPTURE NEEDED:</strong> the Deck side of this pair needs an updated shot, since the Deck was finished out in v0.7.0: the same Shibuya Terminal spot and framing as the Classic shot above, on the phone, HUD style DECK, with the mission strip up, the area name bottom left and the song named on the tape label; frame rate counter off. Save as <code>docs/images/encore-compare-hud-bside.jpg</code>, replacing the older Deck capture.</td>
  </tr>
</table>

**Picture.** Original 4:3, stretched 16:9, then true widescreen, all
with Deck. True widescreen shows more at the sides instead of pulling
the picture wider. Stretch is still the default.

<table>
  <tr>
    <th align="center">4:3</th>
    <th align="center">STRETCHED</th>
  </tr>
  <tr>
    <td><img src="docs/images/encore-compare-picture-43.jpg" width="100%" alt="Real hardware capture in the original 4:3 picture"></td>
    <td><img src="docs/images/encore-compare-picture-stretch.jpg" width="100%" alt="The same place stretched to 16:9"></td>
  </tr>
</table>

![The same place in true widescreen, with more scenery at the sides](docs/images/encore-compare-picture-truewide.jpg)

**Wide culling.** True widescreen with Wide Culling off, then on. On
draws the extra scenery at the edges of the wider view, and that extra
scenery costs performance.

<table>
  <tr>
    <th align="center">OFF</th>
    <th align="center">ON</th>
  </tr>
  <tr>
    <td colspan="2"><strong>CAPTURE NEEDED:</strong> Shibuya Terminal, the same spot and framing as the Picture set above, on the phone: picture set to true widescreen, frame rate counter off, WIDE CULLING OFF shot, then the identical framing with WIDE CULLING ON (the scenery cluster at the left edge is the tell). Pair: OFF shot + ON shot. Save as <code>docs/images/encore-compare-culling-off.jpg</code> and <code>docs/images/encore-compare-culling-on.jpg</code>.</td>
  </tr>
</table>

**Settings menu.** The same Display page in the Classic look, then
Graffiti. Graffiti art and fonts load at run time from your own copy of
the game.

<table>
  <tr>
    <th align="center">CLASSIC</th>
    <th align="center">GRAFFITI</th>
  </tr>
  <tr>
    <td><img src="docs/images/encore-compare-menu-classic.jpg" width="100%" alt="The Display settings page in the Classic look"></td>
    <td><img src="docs/images/encore-compare-menu-graffiti.jpg" width="100%" alt="The same Display settings page in the Graffiti look"></td>
  </tr>
</table>

**New in v0.7.0.** The pieces below are new or changed in this
release and still need their own pictures. Each placeholder says
exactly what to shoot; the checklist that goes with this draft lists
them in the order to take them.

> **CAPTURE NEEDED:** the Encore Phone open in game:
> Shibuya Terminal, free skate, phone on (Menu -> Graphics -> ENCORE
> PHONE: ON), D-pad Up to open it, the MAP screen showing the area map
> with your arrow, the souls and the spots left, the game running
> behind it; frame rate counter off. Save as
> `docs/images/encore-phone-map.jpg`.

> **CAPTURE NEEDED:** the Phone's MUSIC screen: phone open
> as above, MUSIC screen showing a set or your own tracks with
> shuffle; on the phone build it stands beside the on-screen stick.
> Save as `docs/images/encore-phone-music.jpg`.

> **CAPTURE NEEDED:** the one-page Music menu: Menu
> (Minus) -> MUSIC, one shot of the page showing its sections (Play,
> Custom Tracks, Sound, District Soundtracks, Help). Save as
> `docs/images/encore-music-page.jpg`.

> **CAPTURE NEEDED:** the Skater settings rows: Menu ->
> Controller -> Skater, the section showing BOOST STEERING, AIR
> STEERING, AIR DASH and CANS FROM TRICKS, with the steering rows set
> to a step (3X) so the steps show. Save as
> `docs/images/encore-skater-settings.jpg`.

> **CAPTURE NEEDED:** Boost on Hold, mid-drain: Menu ->
> Controller -> Skater -> BOOST: HOLD, HUD style DECK, then in game
> hold boost and capture while the Deck's can level is part drained,
> neither full nor empty. Save as `docs/images/encore-boost-hold.jpg`.

> **CAPTURE NEEDED:** an air dash mid-burst: Menu ->
> Controller -> Skater -> AIR DASH: ON, jump, press boost in the air
> and capture the first frames of the burst, flames and blur showing,
> stick held the way you are pushing. Save as
> `docs/images/encore-air-dash.jpg`.

> **CAPTURE NEEDED:** a trick-earned can landing: Menu ->
> Controller -> Skater -> CANS FROM TRICKS: BOTH and BOOST: HOLD, HUD
> style DECK; land a rail trick (or a chained air trick) and capture
> the moment the can count flashes on the Deck HUD. Timing shot: a
> frame either side is fine. Save as
> `docs/images/encore-cans-flash.jpg`.

<table>
  <tr>
    <th align="center">ORIGINAL</th>
    <th align="center">CLOSE</th>
  </tr>
  <tr>
    <td colspan="2"><strong>CAPTURE NEEDED:</strong> Camera Feel pair: the same spot and framing in Shibuya Terminal, standing still, Menu -> Controller -> Camera -> CAMERA FEEL: ORIGINAL shot, then the identical framing with CAMERA FEEL: CLOSE (nearer and lower). Pair: ORIGINAL shot + CLOSE shot. Save as <code>docs/images/encore-compare-camera-original.jpg</code> and <code>docs/images/encore-compare-camera-close.jpg</code>.</td>
  </tr>
</table>

> **CAPTURE NEEDED:** the Achievements mixtape:
> achievements turned on, the achievements page showing the
> forty-track mixtape cards. Save as
> `docs/images/encore-achievements.jpg`. If an unlock popup shows
> during the session, grab that too, as
> `docs/images/encore-achievements-popup.jpg`.

<table>
  <tr>
    <th align="center">OFF</th>
    <th align="center">ON</th>
  </tr>
  <tr>
    <td colspan="2"><strong>CAPTURE NEEDED:</strong> Wide Menus pair: picture set to true widescreen, the pause screen with Menu -> Display -> WIDE MENUS: OFF, then the same screen with WIDE MENUS: ON, laid out for the wide screen. Pair: OFF shot + ON shot. Save as <code>docs/images/encore-compare-widemenus-off.jpg</code> and <code>docs/images/encore-compare-widemenus-on.jpg</code>.</td>
  </tr>
</table>

The paired layout here was prompted by how clearly
[ReJet](https://github.com/Rossybergg/ReJet) shows its own changes. The
words, captures and code on this page are this project's own.

<a id="install" name="install"></a><img src="docs/branding/headers/A-install.png" width="520" alt="Install">

### Switch

You need a Switch running Atmosphère with title takeover, and the
standalone US *Jet Set Radio Future* disc.

1. Download `jsrf-encore-v0.7.0.zip` from the
   [v0.7.0 release](https://github.com/Eladerino/jsrf-encore-nx/releases/tag/v0.7.0).
2. Extract it at the root of the SD card. It makes the folder
   `sdmc:/switch/jsrf-encore/` with `jsrf-encore.nro`, `options.txt`,
   `READ-ME-FIRST.txt`, the licence files and an empty `game/` folder.
3. Put your game files in `game/`: either the extracted disc (`default.xbe`
   and `Media/`) or a single `.iso`. With an `.iso`, leave a few GB free on
   the card; the first launch takes a few minutes while it unpacks.
4. Launch through title takeover: hold R while starting any installed game,
   then pick JSRF Encore in the homebrew menu. Applet mode (the Album) does
   not give homebrew enough memory, and the game says so on screen.

Saves live in `save/` beside the `.nro`; copy that folder to back them up.

Read the Status section before you play: this Switch build is compile
verified only and has not run on a console.

### Android

Build the app from source with your own disc
([launcher/android](launcher/android/README.md)), or use the APK from the
release page.

Updates install in place over the build you have; your saves and settings
carry over.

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

<a id="settings" name="settings"></a><img src="docs/branding/headers/A-settings.png" width="520" alt="Settings">

The in-game menu's choices are kept in the `settings` file beside the
`.nro`.

`options.txt` holds the boot-time settings in plain text, with a note on
every line, and ships at the recommended defaults: render scale 1x, 4x
anisotropic filtering, the 60 fps cap, post-processing and every diagnostic
off.

Render scale above 1x is the setting that costs the most. The port is tuned
for stock clocks, so overclocking is not needed; if you choose to, it is at
your own risk.

<a id="reporting-bugs" name="reporting-bugs"></a><img src="docs/branding/headers/A-reporting-bugs.png" width="520" alt="Reporting bugs">

Open an [issue](https://github.com/Eladerino/jsrf-encore-nx/issues) with the
run's log attached. The log is off by default: set `log=1` in
`options.txt`, play up to the problem, and attach
`sdmc:/switch/jsrf-encore/Logs/last-run.log` (the run before it is kept as
`previous-run.log`). On Android, the app can export the log from its own
menu.

<a id="building-from-source" name="building-from-source"></a><img src="docs/branding/headers/A-building-from-source.png" width="520" alt="Building from source">

**Switch build.** [`tools/switch/build.sh`](tools/switch/build.sh) does the whole Switch
build on Linux or WSL2: it installs devkitPro if it is missing, recompiles
your own disc image or extracted folder, checks that it is the standalone
US build, builds the engine and lays out a folder ready for
`sdmc:/switch/jsrf-encore/`. The generated code, the game files and the
built `.nro` stay on your machine and must never be added to this
repository. The build stops if the generated code has no back-edge yield
points; `tools/regen/check_back_edge.sh` is that check.

**Mac build.** On a Mac, [`tools/macos/build.sh`](tools/macos/build.sh) makes the app from
your own disc the same way; [docs/mac.md](docs/mac.md) has the steps. It has
not been run on a Mac yet: the Encore menu and the Deck HUD are not on the
Mac build, which shows the game's own HUD and keeps its settings in the
menu bar.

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

<a id="credits" name="credits"></a><img src="docs/branding/headers/A-credits.png" width="520" alt="Credits">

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
  laid out, including what changing skater anywhere and the volume mixer
  need.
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
  lock-on, the version shown and true widescreen. The Encore Phone's
  watch and radio box are **Marouanbou**'s ideas.
- **Claude**, an AI coding collaborator on this port, including the Deck
  HUD work and the Side B cassette icon and banner.
- **Smilebit and SEGA**, who made the game.

If your work is here and you are not, or a line is wrong, please
[open an issue](https://github.com/Eladerino/jsrf-encore-nx/issues) and it
will be put right.

<a id="license" name="license"></a><img src="docs/branding/headers/A-license.png" width="520" alt="License">

JSRF Encore is a fork. The program as a whole is distributed
under the GNU General Public License, version 3 only (GPL-3.0-only;
[LICENSE](LICENSE)). Individual parts keep their own licences. Code that
came from JSRF Unleashed and xboxrecomp was
published under MIT and keeps that notice
([LICENSES/MIT-xboxrecomp.txt](LICENSES/MIT-xboxrecomp.txt)); the MCPX
audio-processor and NV2A code extracted from xemu stays LGPL-2.1-or-later. See
[NOTICE](NOTICE) for every third-party part and its licence.

<a id="legal-notice" name="legal-notice"></a><img src="docs/branding/headers/A-legal-notice.png" width="520" alt="Legal notice">

The releases contain the engine: the runtime (the kernel layer and the
graphics and audio hardware models) and the game's own code, machine-translated
to native code.

They contain **no game data**: no textures, models, music, video or text.
They do nothing without the files from your own copy of the game. This
repository holds no game code at all; that is generated on your machine from
your own disc. It is the same approach as
[Ship of Harkinian](https://github.com/HarbourMasters/Shipwright) and
[Zelda 64: Recompiled](https://github.com/Zelda64Recomp/Zelda64Recomp).

*Jet Set Radio Future* is © SEGA. This is an unofficial fan project, not
affiliated with or endorsed by SEGA. If you represent a rights holder and have
a concern, please open an issue.

<a id="ai-assistance" name="ai-assistance"></a><img src="docs/branding/headers/A-ai-assistance.png" width="520" alt="AI assistance">

This project is developed with help from AI coding tools. Testing limits
for a release are named on this page and in its release notes.

