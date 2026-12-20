# Switch port: testing notes

How Switch testing works, what the fast-path machinery does, and the
current state of the port's known issues. Performance figures are
measured on real hardware (Atmosphère emuMMC, title takeover)
unless stated otherwise. The v0.2.0 release figures were measured
at overclock CPU 1963 / GPU 1152 / mem 2366 MHz; the machinery
measurements in the Measured state section are from the earlier
builds they describe, at mem 2133 MHz, and are kept as the record
of those changes.

## Workflow

- Build on the build machine under WSL2: `git pull`, then
  `SKIP_RECOMP=1 tools/switch/build.sh <path to game image>`. The disc
  image, the generated C (port/recomp/gen) and the .nro/.elf stay on
  that machine; only logs are shared from a test run.
- All test settings live in options.txt beside the .nro. build.sh
  writes it only when missing, so edits persist between builds.
- Run tools/switch/prof.sh over a run's log BEFORE rebuilding: it
  resolves the sampler's addresses against the .elf that matches the
  run. Crash reports print nro+ offsets; resolve them the same way.
- A useful test report is the run's log, its prof.txt / prof-pcs.txt,
  and a note of the route taken (title, save load, character select,
  which stage) and anything seen on screen.

## The fast GPU path (fast_gpu)

fast_gpu (RECOMP_NV2A_FLUSH_ACK) is on by default on Switch;
fast_gpu=0 in options.txt turns it off. It lets the title run ahead
of the GPU thread instead of serialising on every flush. Four pieces
of it are load-bearing:

- **Make-space branch choice** (port/recomp_manual.c, the
  sub_001910E0 override). D3D's spin loop is a plain unsigned compare
  with no handling for a wrapped pushbuffer ring: across a wrap
  (DMA_GET numerically ahead of DMA_PUT) the compare can never
  succeed, because GET is republished as the new, smaller PUT and the
  waiting title submits nothing more. Rule: across a wrap, always
  take the sleeping branch (raise a small answer into sleep range,
  leave a large one); on a linear ring, clamp as before. The
  sleeping branch wakes on software method 5.
- **The acknowledgement walk** (src/kernel/xbox_memory_layout.c).
  On a wrap the walk must find the ring's jump, which sits at the
  ring's end; the search bound is 1 MB of tail, and the snapshot
  windows the walk reads from are the same 1 MB, so the tail is
  never read live after GET has been released. The walk stops at
  the jump, so the bound is a cap, not a cost.
- **Subroutine validation** (src/kernel/nv2a_pb_scan.c). CALL
  targets and the jump hops followed out of a subroutine are both
  validated against the 64 MB RAM size; a target past the end of
  RAM ends the walk instead of being dereferenced.
- **Software-method delivery.** A raised method can be lost if the
  PGRAPH status word is cleared read-then-store while the timer
  thread raises another; the clears are compare-exchange, raised
  bits are re-raised if delivery stalls, and the vblank DPC
  finishes its acknowledgement from inside its own spin. A lost
  method 5 was the cause of the long make-space freezes.

Two renderer guards belong to the same story:

- **Draw validation** (src/nv2a_gl/nv2a_gl.c, do_draw_body). A draw
  whose index range runs outside guest memory is dropped and
  counted in the log ("draw N dropped: attribute ... outside guest
  memory"). Before this guard, such a draw took the vertex cache's
  content hash off the end of guest memory and faulted.
- **Vertex cache hashing.** The cache's content hash (also the
  texture cache's verify hash) folds with the aarch64 CRC32
  instructions where available, two chains side by side (CRC-32 and
  CRC-32C) for a 64-bit value; RECOMP_GL_CRC32HASH=0 restores the
  software hash. Values are compared only within a run.
- **Unchanged uniforms.** The GL backend skips a small uniform (16
  bytes or less) when the program already holds that exact value;
  the GL profile prints how many calls were sent and skipped each
  second. RECOMP_GL_UNIFORM_SKIP=0 sends every call.

## The clock floor (clock_floor)

A boot can draw GPU 307 MHz instead of the stock 384, and a run on
that draw fails the stock-clock gate. clock_floor (on by default)
reads the three clocks at boot and every 2 s, and in handheld mode
raises any that reads below stock back to stock (1020 / 384 /
1331.2 MHz), with a `[SWITCH] clockfloor:` line for each correction.
It never lowers a clock, never sets one above stock and does nothing
docked. If something keeps pulling a clock down (four corrections
inside a minute), it stands down for the rest of the boot and says
so. clock_floor=0 turns it off; a lower clock_watch override becomes
that domain's floor.

## Draw distance (DRAW DISTANCE)

The Graphics page's DRAW DISTANCE row (`draw_distance=` in
options.txt, 0 by default) wraps the game's zone picker
(sub_0006A970, `this` the scenery object at 0x20C6C0), so it needs a
regen-aware build: the wrapped body is renamed `_gen` at configure
time. What it does today:

- NEARBY and FAR rewrite the item fade constants at 0x1CA6B8 (the
  game's 0.02, 450, 500) to fade in from 900 to 1000 or from 1350 to
  1500, twice and three times the game's reach, and ORIGINAL puts the
  game's bits back. They are written only when they read as one of
  those three sets, so a wrong address leaves them alone.
- Adding the 3 or 6 nearest zones' scenery after the game's pick is
  not in yet. The zone records' layout has to be read from this port's
  own generated sub_0006A970 first (build check 3), and the log below
  confirms where the pick writes.
- ORIGINAL with the log off is a plain call through.

The row applies at once: the menu only stores the number, and the
wrapper makes the change on the game thread at its next pick. The
picker and fade addresses are ReJet's research; the code is Encore's
own. Not yet built or run on a console.

Build checks, on the build machine:

1. Configuring prints `Generated code: <file> compiled with
   sub_0006A970 renamed _gen`. A link error naming
   `sub_0006A970_gen` means the generated code has no function at
   that address.
2. `awk '/^void sub_/{f=$2} /0x1CA6B8|0x1CA6BC|0x1CA6C0/{print FILENAME": "f}' port/recomp/gen/*.c | sort -u`
   lists every function that reads the fade constants. NEARBY and FAR
   change what all of them read, so send the list: if anything other
   than item drawing reads them, the write has to be narrowed.
3. Send the generated body of sub_0006A970 (and the functions it
   calls) from `port/recomp/gen/`. That is this port's own code, and
   the zone record layout for the scenery half is read from it.

The flight:

1. Stock clocks: sys-clk off, handheld, `clock_floor=1` (the
   default). In options.txt: `log=1` and `JSRF_DRAWDIST_LOG=1`. In
   the menu: Display > SHOW FRAME RATE and SHOW FRAME TIME (MS) on.
2. Dogenzaka Hill in free skate. For each of ORIGINAL, NEARBY and FAR
   (set from the menu): skate the same route for about a minute, then
   at one fixed spot make five quick 180-degree turns.
3. Note for each setting the lowest and usual frame rate in the
   turns, the longest frame time, how far away spray cans first show,
   and any building pop-in (expected unchanged for now).
4. Send `Logs/last-run.log`.

What passes, in the log:

- `[DRAWDIST] t=... item fade NEARBY: from 900 to 1000` (and FAR,
  ORIGINAL) as each setting is picked, and no `the item fade at
  001CA6B8 reads ...` line.
- Once per stage: `[DRAWDIST] ... stage N, the scenery object after a
  pick: ...` (the object's first 64 bytes).
- Every 300 frames: `[DRAWDIST] t=... stage N LEVEL (zones to add Z,
  not yet in): P picks over F frames, C changed the object; bytes
  changed most (+offset x picks): ...; callers: ...; item fade LEVEL`.
  Offsets that change on nearly every pick are bookkeeping; the ones
  that change only now and then, as the camera moves between zones,
  are the pick's output. Send the lines from the route.
- Spray cans visibly show from further away at NEARBY and FAR, with
  no flicker at the new edge, and the frame rate stays with
  ORIGINAL's (items alone should cost little).

## Measured state

- Current release (v0.3.0, standing on the v0.2.0 cycle's
  measurements, the GL device thread on by default,
  mem 2366 MHz): the garage holds the 60 fps cap, Shibuya
  Terminal and Dogenzaka Hill sit near 60 with their busiest
  views around 50, Chuo Street around 57, and 99th Street
  around 49 with dips into the low 30s in its densest views.
  These are medians over each area's play time, from test
  builds with the profiler running.
- Title average rose from 26.5 fps (serial path) to 32.7 fps with
  the fast path and snapshot walk; light scenes reach the 60 cap.
- Bulk index runs on the GPU thread took the run average from
  44.4 to 51.2 fps. Skipping the per-open case walk on SD removed
  a similar amount of title-side file time.
- On the pre-thread build measured here, gameplay was typically
  40-60 fps; heavy districts (Shibuya terminal, 300-680 draws)
  ran at a median of about 40 fps, where the game thread was the
  limit. The GL device thread is the change that moved those
  districts up to the v0.2.0 figures above. The lifted
  code keeps guest registers in host registers (RECOMP_FAST_MEM;
  JSRF_SLOW_MEM=ON reverts), which is where the last gain came
  from: the same district measured 28-40 fps before it. The log
  line "[MANUAL] generated code: fast guest memory" confirms the
  fast path is live in a build.
- A 470-second soak on the current delivery machinery completed
  with no freeze and no crash, 2,190 software methods delivered.
- The guest heap lock (v0.3.0) soaked across runs 27, 28, 30
  and 31, about an hour of play with saves and loads, with no
  corruption and no freeze attributable to it.

## Open items

- **Red/blue channel split.** Seen twice in the hideout area on
  pre-guard builds: red and blue copies of the scene offset to
  either side, intermittent. It has not recurred since draw
  validation landed, and no dropped draws were logged in the runs
  since. If it recurs, check the same log for dropped-draw lines
  at that moment before treating it as a separate bug; a
  screenshot that shows whether the HUD splits too is the other
  useful evidence.
- **Boost blur in widescreen.** Closed as shipped in v0.2.0:
  screen-space blur quads that sample a rendered surface are no
  longer squeezed (RECOMP_WIDE_FX_FULL=0 restores the old
  behaviour), and upstream v0.6.1's boost heat haze fix
  (RECOMP_WIDE_FILL) is merged. If a boost effect still shows a
  boxed edge on hardware, report the area with a screenshot;
  the practical test area is Dogenzaka (the hideout has no
  paint cans to build boost charge).
- **Vertex hashing cost.** Even with CRC32 the content hash is a
  visible share of the GPU thread; whether more is worth taking
  there is a profiling question, answered by prof.sh over a
  heavy-scene run.
- fast_gpu and the GL device thread have both been the default
  through two releases and many hours of soak since. The one
  exception on the record is the freeze below.
- **One freeze (run 29).** In Rokkaku-dai Heights the game
  thread waited inside KeWaitForSingleObject for at least
  24 seconds while the GPU ring sat empty: a lost wake in the
  completion path, cause unproven. It has not recurred in
  about thirty minutes of retesting since (runs 30 and 31,
  the same area included). Since v0.3.0 the frame watchdog
  names both sides of the GPU wait when it trips, so a
  recurrence identifies itself; that log is the evidence to
  send.
- **Stock-clock measurements.** Every figure in these notes is
  at the overclock above. A stock-clock pass over the same
  areas is owed; the v0.3.0 release notes promise it publicly.
- **Draw distance. Closed.** The census ran (run 25), the
  trial option was built and tested on hardware (run 31),
  and every threshold, 1024 included, broke the skybox and
  the water: single huge draws span near and far, so a
  three-sample distance test cannot spare them. Removed.
  The only route back is testing every vertex, which is not
  planned. The DRAW DISTANCE row above is a different thing:
  it works on the game's own zone pick and item fade, and
  never tests a draw's distance.
