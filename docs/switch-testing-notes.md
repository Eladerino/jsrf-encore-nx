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

## Where an engine thread's time goes (thread_cpu)

The sampling profiler (`sample=1`) counts a thread that is asleep in the
kernel at the call it sleeps in, so lock functions in a profile can mean
instructions or time spent waiting for a lock to come back. `thread_cpu=1`
logs, every 2 s, the share of wall time each engine thread actually ran on
a core, read from the kernel's own per-thread count (`[SWCPU]` lines). An
engine thread near 100% is CPU-bound; one well under is losing the rest to
waiting. Log only, off by default. Pair it with `RECOMP_LOCK_WATCH=1`,
whose `[LOCK]` lines say how long each thread queued for the guest lock.

## What KickOff costs the game thread (kick_time)

Each time the game hands its push buffer to the GPU (D3D's KickOff), the
game thread wakes the flush-ack and pushbuffer threads and spins until the
flush bit clears. `kick_time=1` logs, every 2 s, how many KickOffs ran, the
game-thread time spent inside them and the longest one (`[KICKT]` lines).
Log only, off by default. Divide the ms/s figure by passes per second to
get ms per pass.

## Fewer wake-up calls per KickOff (kick_lean)

On the Switch, signalling a condition variable is a kernel call whether or
not a thread is waiting on it, and each KickOff signalled up to three.
`kick_lean=1` (off by default) signals only when the thread is actually
waiting; every thread still wakes exactly when it did. Host test:
`python3 tests/kick_lean/run.py`. Fly it with `kick_time=1` to compare the
time inside KickOff.

## Lean critical sections (cs_lean)

cs_lean=1 (off by default) cuts the bookkeeping around the game's own
critical sections without moving the point where the guest lock
changes hands, which is what the closed cs_fast trial (PR 27) moved.
With it on, a take or release finds its host lock without the
table's rwlock, the lock watchdog's owner record is found from a
per-thread cache instead of a 64-slot scan, a release skips the
waiter scan when nobody is waiting, the guest lock's retake reads
the thread's priority without the handle table's mutex, and the 2 s
kernel summary reuses the call's clock read. Host test:
`python3 tests/cs_lean/run.py`.

What to watch in a flight: nothing should look different. Audio,
loading screens and New Game behave as with cs_lean=0; a stall, or
`[CS]` or `[LOCK]` lines the cs_lean=0 run does not print, is a
regression.

## The host draw sort (draw_sort)

Every frame the game sorts its draw list by a 32-bit key with four
radix passes of its own code. draw_sort=1 (off by default) sorts it
once on the Switch's own CPU instead and leaves the list, its tail and
the 512 chain words exactly as the four passes would; tests/draw_sort
checks that byte for byte against a model of the passes. A list it
cannot trust is left to the game's code, with a `[DRAWSORT]` line for
the first few. Its saving on a Switch is not measured yet.

## The draw on its own thread (draw_behind)

Experimental and off by default. `draw_behind` moves the game's draw
phase (CActMan::draw, sub_00013930, about 12 ms of a 36.7 ms pass at
99th Street) onto a host thread of its own. It is a new wrap in
port/recomp_manual.c, so it needs a gen run: a build that reuses an
older port/recomp/gen (SKIP_RECOMP=1) may never call it, and then the
`[DRAWB]` lines count no draws. The code and the list of what the two
threads share without a lock are in port/draw_behind.c.

- `draw_behind=0`: as before; nothing runs.
- `draw_behind=1`: the draw runs on the other thread and the game
  waits for it. No speedup. It checks that the draw is correct off
  the game's thread (registers, x87 and SSE state, its own TIB and
  guest stack, kernel calls, running outside the guest lock).
- `draw_behind=2`: one pass behind. The game waits for the previous
  draw, hands this one over and goes on with the next pass's logic
  at once. The first three draws are waited for, to learn how the
  function returns; if a later one returns differently, every draw is
  waited for from then on (a `CONTRACT` line says so).
- `draw_behind=3`: as 1, but the draw thread takes the guest lock like
  any other guest thread. Only for bisecting: if 3 plays and 1 does
  not, running outside the lock is what breaks.

Every 2 s, three `[DRAWB]` lines: draws handed over, overlapped,
waited for and run in place; how long the game waited (for the draw
before, and on draws it waited for); how busy the draw thread was and
its longest draw; KickOffs on each thread and how many on the game's
thread found a draw running and waited (the render lock); how often
the pushbuffer's put moved between draws; the draw thread's kernel
calls and IRQL raises; and pointers into the game's stack the draw
was given. A `WATCHDOG` line means a draw has been in flight over
500 ms.

What decides it:

- Mode 1 first. It must play like 0. "Pushbuffer put moved outside
  the draw" near zero and "0 on the engine" KickOffs mean the logic
  issues no D3D of its own; if both are high (Present, say), mode 2
  as built cannot be safe. "Holding a lock" must stay 0.
- Mode 2 then. "Engine waited ... for the draw before" near 0 ms/s
  with the pass shorter means the overlap is real. Any KickOffs "while
  a draw ran" on the engine, any `CONTRACT` line, engine-stack refs,
  IRQL raises or a crash a few minutes in (an object the logic freed
  while the draw still read it, the main risk) is a no-go for that
  build.

## What the draw shares with the logic (hazard_trace)

Whether mode 2 can be made safe comes down to which guest memory the
draw (EXEC) and the rest of the pass (MAIN: the logic for the next
pass) both touch. The hazard trace records that, with the passes still
run one after the other, and writes the list to `hazards.txt`. The code
and what it does not see are in port/hazard_trace.c.

Build: it needs a hazard build, which hooks every guest load and store
in the generated code. On the Switch:

    JSRF_GEN_OPT="-O2 -DRECOMP_HAZARD_TRACE" SKIP_RECOMP=1 tools/switch/build.sh <game image>

This recompiles the generated C without regenerating it, and CMake
adds port/hazard_trace.c and the phase marks in the draw and KickOff
wrappers when it sees the flag. On the LOQ PC, the same flag:
`cmake -S port -B build-hz -DCMAKE_BUILD_TYPE=Release
-DJSRF_GEN_OPT="-O2 -DRECOMP_HAZARD_TRACE"` (copy
templates/runtime/recomp_types.h over port/recomp/gen/recomp_types.h
first if the generated set is older than this; build.sh does that
itself). It is slow even with the trace off, and with it on every
access on the game and draw threads is looked up in a table, so expect
a fraction of normal speed. Never ship or time a hazard build. A normal
build ignores hazard_trace and says so once in the log.

Run: `hazard_trace=1`, `log=1` and `draw_behind=0` (or 1, which also
checks the draw thread) in options.txt; on the PC, RECOMP_HAZARD=1 and
RECOMP_DRAW_BEHIND in the environment. With `draw_behind=2` it refuses
and records nothing. Play the 99th Street patrol for a few minutes,
with crowds and police on screen: every 300 passes hazards.txt is
rewritten beside the log (Logs/ on the Switch, the working directory
on the PC) with the whole run's counts, and one `[HAZARD]` line goes to
the log.

Reading hazards.txt: one line per word, kind and MAIN call site, most
hits first: the kind (`main-writes-exec-read`: the logic wrote a word
the draw read; `main-reads-exec-write`: the logic read a word the draw
wrote; `both-write`), the guest word, hits, "open" hits, the MAIN call
site and the draw's. Open hits are the ones before the engine's first
KickOff after the draw: in mode 2 a KickOff waits for the draw, so
only those can really overlap it. Then a summary by 4 KB page with
the region it is in (image, heap, contiguous). The call sites are nro
offsets: `tools/switch/prof.sh Logs/hazards.txt` prints the file with
each one replaced by its function, using the .elf of that build. The
`[HAZARD]` line also says how many words a draw touched and whether
anything was dropped (tables full) or recorded on two threads at once
(collisions, which should be 0).

What it means for mode 2:

- A short list (tens of words, a few pages) with the hits in a few
  known objects: go. Each one gets a fix in draw_behind: a value the
  draw reads and the logic changes (a camera matrix, a timer) is
  copied at hand-off or double-buffered; a word both write (a counter)
  gets a lock or moves to one side; a word the logic reads back after
  the draw wrote it is taken from the finished draw instead.
- Hits that are not open (they come after a KickOff) are already
  serialised by the render lock; they matter only if that wait goes.
- Thousands of words spread over the heap, the actor lists or D3D's
  state: mode 2 as built is not safe, and the overlap needs a
  different cut (a smaller part of the draw, or the logic's D3D
  deferred) before it is worth fixing words one by one.

The overlap budget, at the end of hazards.txt and in a second
`[HAZARD] overlap budget` line, is about that different cut. For the
last 300 passes it gives the draw's time, MAIN's time to its first open
hazard, to its first KickOff and in all, and what a cut that waits for
the draw at MAIN's first conflicting access could still hide per pass,
beside what mode 2 as built would. Then the accesses that came first
most often, by word and MAIN call site: the ones such a cut would have
to move first. The hooks slow every access, so the milliseconds are
larger than in a normal build; compare the columns with each other,
not with a normal build's profile. Unlike the hazard table the budget
is per window and never fills up.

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
  planned.

## Button remapping (Controller > BUTTONS)

The map is `src/input/pad_remap.h`, one `pad_map=` line in the settings
file, written only once something is changed. Host test:
`python3 tests/pad_remap/run.py`. Not flown yet. On the console, about ten
minutes, no special build options:

1. Before touching the new rows, skate for a minute: jump, boost, spray,
   camera and pause are where they were. Nothing named `pad_map` is in the
   settings file.
2. Controller > BUTTONS, in both MENU LOOKs: the button pictures are sharp
   and the right ones for the pad, handheld and docked.
3. SPRAY / TALK: right, A, then R. R and ZR both spray. The R press must
   not turn the menu's page.
4. JUMP / OK: A, then A. JUMP shows A and BOOST DASH shows B, and the game
   agrees. In the game's own menus A is now OK and B is back.
5. Open a prompt and press Minus: it shuts and the menu stays open. Open
   one and wait: it shuts after ten seconds with nothing changed.
6. Turn NINTENDO LAYOUT on: A and B, and X and Y, trade places in the rows
   and in the game.
7. Close the game and start it again: the choices are still there.
8. RESET BUTTONS, then check jump, boost and spray once more.
9. With a second pad connected, bind from it, and check split screen.

On a phone, about five minutes, with a controller:

1. No controller in: the BUTTONS rows are grey, and a tap opens nothing.
2. Controller in: tap SPRAY / TALK's second box and press RB. RT and RB
   both spray, and the press does not turn the menu's page.
3. Open a prompt and shut it three ways: CANCEL, the phone's Back, and the
   controller's View button. The menu stays open each time.
4. Swap JUMP and BOOST DASH, close the app, open it: still swapped. Then
   RESET BUTTONS.
5. Controller out: the on-screen buttons do what they always did.
