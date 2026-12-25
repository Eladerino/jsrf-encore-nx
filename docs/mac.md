# JSRF Encore on a Mac

There is no Mac download. The app is made on your own Mac, from your own copy
of the game, with one command.

**This has not been run on a Mac yet.** The code compiles for one; whether the
game plays is what the first build will show.

## What you need

- A Mac with an Apple chip (M1 or later) on macOS 12 or later. The Apple menu,
  **About This Mac**, says which chip it has.
- The standalone US disc of Jet Set Radio Future, as an `.iso` or as the folder
  with `default.xbe` in it. European and Japanese discs and the Sega GT 2002
  combo disc will not work, and the build says so early on.
- About 15 GB of free space.

## Steps

1. Open **Terminal** and get Apple's command line tools. A window asks to
   install them; let it finish.

   ```sh
   xcode-select --install
   ```

2. Install Python from [python.org](https://www.python.org/downloads/) if you
   don't have version 3.10 or later. The one Apple ships is too old.

3. Get JSRF Encore:

   ```sh
   git clone https://github.com/Eladerino/jsrf-encore-nx.git
   cd jsrf-encore-nx
   ```

4. Build it. Type the first part with the space after it, drag your `.iso` or
   game folder from Finder into the Terminal window, then press Return:

   ```sh
   tools/macos/build.sh
   ```

   If something is missing it stops and says what to do. It is safe to run
   again.

5. When it says **Done**, open the `dist-mac` folder and drag **JSRF Encore**
   to Applications. Open it, and choose your game when it asks.

The app works only with the game it was built from. Don't pass it on: it has
the game's own code in it.

## What is different from the Switch version

Settings are in the menu bar at the top of the screen. Encore's own menu and
its Deck HUD are not on the Mac yet, so the game shows its original HUD.

## If it goes wrong

Send `build-mac.log` from the `jsrf-encore-nx` folder if the build stopped
while translating the game, or the last screen of Terminal if it stopped
later. If the game itself crashes, its log is `last-run.log` in the game's
own folder.

## Updating

```sh
cd jsrf-encore-nx
git pull
tools/macos/build.sh
```

Give it your game the same way as the first time.
