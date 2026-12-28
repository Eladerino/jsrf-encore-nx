JSRF Encore v0.7.2 PGO TRAINING BUILD (v3, fixed recording)
=============================================================

Thank you for doing this. This is not a normal release. It is a
training build of the exact code that ships as v0.7.2, instrumented
to record which parts of the game actually run while you play. Your
recording comes back to us as a profile, and a later build compiled
against it lays the hot code out better. That is how this project
gets a speed improvement it can honestly claim.

WHY A V2: the first 0.7.2 training build had a bug in the
recording itself. The counters were written to a folder path that
does not exist on the card, so a full session recorded nothing and
the pgo folder stayed empty. That is fixed in this build: the
recordings now land as files directly in the pgo folder. If you
ran the first build, thank you, and sorry: that session could not
be saved. This one can.

Two things to know up front:

- This build is SLOWER than the normal game. The counters cost
  speed on purpose. Judge nothing about performance from it.
- The recording is counters only. No game code, no save data, no
  personal information is in it.

INSTALL
-------

Copy the switch/jsrf-encore/ folder to your SD card the way you
install any Encore update: replace the .nro, keep your game files
and saves. Your saves work with this build and with the normal
build afterwards.

THE SESSION (about 30 to 45 minutes)
------------------------------------

Recording is already on when the game starts. There is nothing to
set up and nothing to arm.

Play one varied session. Representative matters more than long:

- Boot, the title screen, and a little time in the menus. The
  overlay menu and the phone both count.
- The Garage, then several districts, not just one: 99th Street,
  Shibuya Terminal, Chuo Street and Dogenzaka Hill are the heavy
  ones.
- Normal skating, grind chains, boosts, falls.
- A mission or two, and a race if one is at hand.
- Some graffiti, small and large.
- A couple of minutes standing idle in a busy place.

Try not to spend the whole session in one spot or one menu. The
profile would describe that session, not the game.

FINISHING
---------

Note: this v3 build replaces the v2 training build. If you
recorded a session with v2, its recomp_0004.gcda and
recomp_0006.gcda cannot be used; the other ten files from that
session are still good, and this build records all twelve
properly.

This refresh also carries the battle lap counter, race position
and trick name HUD anchoring fixes.

1. Open the menu, go to the INFO page, and turn RECORD PGO PROFILE
   off. That writes one last recording.
2. Wait a few seconds, then close the game the way most people
   do: press HOME and choose Close Software. That is fine and
   expected. The recordings are saved as you play, so closing
   from HOME loses nothing.
3. On the card, find the folder switch/jsrf-encore/pgo/ and zip
   the WHOLE folder, exactly as it is. Do not rename anything in
   it. The recordings are the .gcda files sitting directly in
   that folder (recomp_0000.gcda and friends, about a dozen).
4. Send the zip back. If you can, include the log beside it:
   switch/jsrf-encore/Logs/last-run.log. Its lines prove the
   recordings ticked and tie the profile to this exact build.
   (The log is only written if log=1 in options.txt.)

Even if the game crashes or you close it from HOME, the recordings
up to the last minute survive. The switch-off at the end is for a
clean, complete set.

Thank you again. One varied session from one player is a usable
profile, and several can be merged into a better one.

JSRF Encore is an unofficial fan project, not affiliated with or
endorsed by SEGA. Jet Set Radio Future is (c) SEGA. The program as
a whole is GPL-3.0-only; see LICENSE and NOTICE in the folder.
