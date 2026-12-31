"""Compile the HUD catches' decisions (port/hud_rules.h) and the Deck kit
(src/nv2a_dk/dk_hudkit.c), and drive both without the game.

soul_rules: the soul popup's number is taken only when the game's own
count agrees; its fade reads as 0..1 in whichever form the field holds,
and a word that is no fade reads as fully shown; ours shows from the
first confirmed frame until the fade ends, through a moment unseen.
Its numbers run past 99.
soul_log: the log gets one line for each soul caught, one more if the
popup changes hands, and never a flood, with the reason when the notice
stays the game's own.
soul_draw: GET No. N is drawn large in the middle, fades out with the
popup and pops in from small when it first shows.
item_rules: the game's item slot is left to Deck only with no pickup
held or spinning in; a boost is ready by the item stat when it is
known (a pickup held is not a boost), by ten cans when it is not.
item_draw: the deck's BOOST! and Remade's BOOST READY plate follow
that rule.
tags_rules: a count is an area's only if it could be one, and the
tags popup's count is the area's tags only with the area's own total
and no step back. tags_draw: the count sits under the deck at the
right, its tape fills, every tag done turns it yellow, one more tag
kicks it, and Deck leaves the area strip where it is.
left_rules: LEFT is the pair read each frame, shown once a total
agrees with itself, held and hushed on an area change, hidden and
logged once on a count that cannot be one. left_popup: only the
completion the wrap's stamp names is the player's popup, and only
once.
race_rules: the timer is a time only while shown and in range, and
the place and lap are taken only where the stat getter agrees.
race_draw: Deck's timer sits at the top centre, and its place and lap
block at the top left in the score's place.
name_draw: the trick's name under the combo strip, sliding in on the
name node's own slide and fading on its own alpha.
banner_talk: entering Rokkaku-dai Heights. The mission's line is in the
corner alone, types in with the game, slides out for a talk box and back
after it; the centre banner, switched on, shows once an entry, whole.
count_rules, say_draw: the countdown's and the signs' numbers are taken
only where they hold together, and every word is drawn, in the middle,
inside a 4:3 frame, on the game's own fade.
pickup_draw: the pickup's tape, clear of the tags, and the test views.
split_draw: split screen's cassette, each player's words in their own part.
letters: the lettering has what speech needs.
Requires GCC on PATH, including MinGW on Windows.
CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "soul_rules": ["soul_rules: confirm, fade and show rules hold"],
    "soul_log": ["soul_log: a line for each soul caught, and no more"],
    "soul_draw": ["soul_draw:", "faded alpha"],
    "item_rules": ["item_rules: slot and boost-ready rules hold"],
    "item_draw": ["item_draw: deck"],
    "tags_rules": ["tags_rules: plausibility and the area's total hold"],
    "tags_draw": ["tags_draw: plate"],
    "left_rules": ["left_rules: agreement, settling, bad counts and recovery hold"],
    "left_popup": ["left_popup: the stamp names one popup, once"],
    "race_rules": ["race_rules: timer, place and lap rules hold"],
    "race_draw": ["race_draw: timer"],
    "name_draw": ["name_draw: under the strip"],
    "banner_rules": ["banner_rules: appear, change, end and race rules hold"],
    "banner_draw": ["banner_draw: slap, hold, exit and the long line hold"],
    "banner_talk": ["banner_talk: nothing across the middle"],
    "count_rules": ["count_rules: the countdown and the signs' words hold"],
    "say_draw": ["say_draw: 17 words and the count hold"],
    "pickup_draw": ["pickup_draw: 11 pickups on tape, clear of the tags"],
    "talk_draw": ["talk_draw: calls, bubbles and notices fit every picture"],
    "box_draw": ["box_draw: scores, questions and messages fit every picture"],
    "page_draw": ["page_draw: the loading, pause, notebook, skater, briefing and Garage pages fit every picture"],
    "split_draw": ["split_draw: two, three and four fit every picture"],
    "letters": ["letters:"],
    "banner_skip": ["banner_skip: the game's own banner stands down in Deck"],
    "soul_live_read": ["soul_live_read: course and sheets"],
    "soul_live_gone": ["soul_live_gone: nothing is read"],
    "soul_live_state": ["soul_live_state: shown on track"],
    "soul_live_draw": ["soul_live_draw: the badge in all three"],
}

with tempfile.TemporaryDirectory(prefix="hud_pieces-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Isrc/nv2a_dk", "-Iport",
                         "src/nv2a_dk/dk_hudkit.c",
                         "tests/hud_pieces/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("hud_pieces: all", len(cases), "cases pass")
