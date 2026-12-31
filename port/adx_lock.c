/* A real lock under CRI ADX, the game's music library.
 *
 * port/adx_lock.h says what is wrong with the library's own and holds the
 * rules of this one. This file puts it under the game:
 *
 *   - the library's lock, its nested lock and its buffer lock all take it,
 *     and their three ways out, and "leave it as often as held", give it;
 *   - the music thread's turn, once a vblank, and the five calls the game
 *     makes that change a stream hold it from start to end;
 *   - every wait a guest thread makes lets it go (kernel_bridge.c and
 *     kernel_rtl.c, through xbox_adx_wait_begin and xbox_adx_wait_end);
 *   - where the library would stop for good on a buffer it finds
 *     inconsistent, it says so and goes on.
 *
 * JSRF_ADX_LOCK=0 in options.txt (adx_lock=0) runs the library's own code
 * everywhere instead, as before.
 *
 * Which functions these are, and what each is for, is Rossybergg's finding
 * for ReJet (NOTICE); the addresses are the US disc's.
 *
 * The wraps are here and not in recomp_manual.c because a wrap changes the
 * file the generated function is compiled from, and with it whether that
 * file still fits a recorded speed profile. port/CMakeLists.txt reads the
 * "extern void sub_X_gen" lines below only when its JSRF_ADX_LOCK option is
 * on: on by default, but off on the Switch until a profile is recorded with
 * it. With it off this file is the few empty functions at its end, and the
 * guest lock's own rules (ADX_TURN_FLAG, kernel_bridge.c) are what there is.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

int  xbox_adx_wait_begin(void);
void xbox_adx_wait_end(int count);
int  xbox_adx_in_turn(void);
int  xbox_adx_lock_line(char *out, size_t n);
int  xbox_adx_lock_notice(char *out, size_t n);
void xbox_adx_stress_close(void);
int  adx_call_enter(void);
void adx_call_leave(int took);
int  adx_buffer_enter(void);
void adx_buffer_leave(int took);
void adx_stress_frame(void);

#if defined(JSRF_ADX_LOCK)

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "recomp/gen/recomp_types.h"
#include "xbox_memory_layout.h"
#if !defined(_WIN32)
#include "platform/win32_compat.h"
#else
#include "platform/xbox_winnt.h"
#endif
#include "adx_lock.h"

int  xbox_guest_lock_drop(void);        /* kernel_bridge.c */
void xbox_guest_lock_retake(int held);
int  xbox_game_is_held(void);

#define ARG(n) (*(uint32_t *)((uint8_t *)g_xbox_mem_offset + g_esp + 4 * (n)))
#define GUEST(va) ((uint8_t *)g_xbox_mem_offset + (uint32_t)(va))
#define TURN_FLAG 0x0026173Cu
static void cdecl_return(void) { g_esp += 4; }     /* the caller takes its arguments back */

static void jammed(AdxLock *l);
static AdxLock s_lock = {
    .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER,
    .guest_drop = xbox_guest_lock_drop, .guest_retake = xbox_guest_lock_retake,
    .paused = xbox_game_is_held, .on_jam = jammed,
};
static unsigned long s_holder;          /* the system's id of the thread inside, for the log */
static volatile long long s_jammed_us;
static __thread int t_server;           /* the thread whose turn it is, once a vblank */
static __thread int t_turn;             /* and in it now */

/* JSRF_ADX_STRESS, for finding out in a minute what takes half an hour of
 * play. 1: the turn stands back for a millisecond at every buffer operation,
 * and the last song is started again every 10 to 60 frames. 2: the same with
 * the game's five calls not locked, which has to go wrong, or 1 proves
 * nothing. 3: after 20 s the music thread stops for good inside the lock, to
 * see the game go on without it. */
#ifndef ADX_STRESS_STOP_US
#define ADX_STRESS_STOP_US 20000000
#endif
static int stress(void)
{
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("JSRF_ADX_STRESS");
        int n = e ? atoi(e) : 0;
        if (n) fprintf(stderr, "[ADXT] JSRF_ADX_STRESS=%d\n", n);
        v = n > 0 && n <= 3 ? n : 0;
    }
    return v;
}

static int on(void)
{
    static int v = -1;
    int now = __atomic_load_n(&v, __ATOMIC_ACQUIRE);
    if (now < 0) {
        const char *e = getenv("JSRF_ADX_LOCK");
        now = !(e && *e && !atoi(e));
        if (__atomic_exchange_n(&v, now, __ATOMIC_ACQ_REL) < 0)
            fprintf(stderr, "[ADXT] the music library's lock: %s\n",
                    now ? "a real one (JSRF_ADX_LOCK=0: its own)" : "its own (JSRF_ADX_LOCK=0)");
    }
    return now;
}

static int take(void)
{
    int got = adxl_take(&s_lock, adxl_me(), t_server);
    if (got) s_holder = GetCurrentThreadId();
    return got;
}

static void give(void)
{
    static unsigned long said;
    unsigned long before = s_lock.cross;
    if (adxl_give(&s_lock, adxl_me()) != ADX_GAVE_NOTHING && s_lock.cross != before && said < 8) {
        said++;
        fprintf(stderr, "[ADXT] thread %lu gave the lock thread %lu had taken, from %08X\n",
                (unsigned long)GetCurrentThreadId(), s_holder, ARG(0));
    }
}

static void jammed(AdxLock *l)
{
    char line[256];
    __atomic_store_n(&s_jammed_us, adxl_now_us(), __ATOMIC_RELEASE);
    xbox_adx_lock_line(line, sizeof line);
    fprintf(stderr, "[ADXT] LOCK FAILED: thread %lu waited %d s and it never changed hands; "
                    "going on without it, and so probably without music. %s\n",
            (unsigned long)GetCurrentThreadId(), ADX_JAM_WAITS * ADX_WAIT_MS / 1000, line);
    fflush(stderr);
    (void)l;
}

/* ---- the library's own locks ----------------------------------------------- */

/* Any moment of the turn is one another thread may run in, on a phone. Under
 * JSRF_ADX_STRESS=1 or 2, every buffer operation is such a moment. */
static void stress_point(void)
{
    if (t_turn && (stress() == 1 || stress() == 2)) {
        int held = xbox_guest_lock_drop();
        usleep(1000);
        xbox_guest_lock_retake(held);
    }
}

extern void sub_0013B0A0_gen(void);
void sub_0013B0A0(void)                 /* lock: time-critical, and a count */
{
    if (!on()) { sub_0013B0A0_gen(); return; }
    take(); cdecl_return();
}
extern void sub_0013B0E0_gen(void);
void sub_0013B0E0(void)                 /* unlock */
{
    if (!on()) { sub_0013B0E0_gen(); return; }
    give(); cdecl_return();
}
extern void sub_001437B0_gen(void);
void sub_001437B0(void)                 /* unlock as often as held; returns how often */
{
    if (!on()) { sub_001437B0_gen(); return; }
    g_eax = (uint32_t)adxl_give_all(&s_lock, adxl_me());
    cdecl_return();
}
extern void sub_0013C460_gen(void);
void sub_0013C460(void)                 /* nested lock: skips the lock unless its own count is 0 */
{
    if (!on()) { sub_0013C460_gen(); return; }
    take(); cdecl_return();
}
extern void sub_0013C480_gen(void);
void sub_0013C480(void)                 /* nested unlock */
{
    if (!on()) { sub_0013C480_gen(); return; }
    give(); cdecl_return();
}

/* The pair round every buffer operation only counts. So little that the
 * generated code carries copies of them inside their callers, where no wrap
 * is reached: 13 of the one and 4 of the other in the release builds' (Sudo,
 * Sheet row 2071). CMake looks (JSRF_ADX_BUFFER_INLINED): then both are left
 * alone, since a take whose give is a copy would never end, and the
 * functions with a copy in them hold the lock instead, through
 * adx_buffer_enter and adx_buffer_leave. */
extern void sub_001434D0_gen(void);
void sub_001434D0(void)
{
#if !defined(JSRF_ADX_BUFFER_INLINED)
    if (on()) { take(); cdecl_return(); stress_point(); return; }
#endif
    sub_001434D0_gen();
    stress_point();
}
extern void sub_001434F0_gen(void);
void sub_001434F0(void)
{
#if !defined(JSRF_ADX_BUFFER_INLINED)
    if (on()) { give(); cdecl_return(); return; }
#endif
    sub_001434F0_gen();
}
int adx_buffer_enter(void)
{
    int took = on() && take();
    stress_point();
    return took;
}
void adx_buffer_leave(int took) { if (took) give(); }

/* ---- where it stops for good ------------------------------------------------ */

/* The original is a jump to itself, which keeps the music thread for ever,
 * and the lock with it. Its caller goes on if it returns (ReJet): a glitch,
 * or at worst that one stream is silent. */
#if !defined(JSRF_ADX_NO_ERROR_STOP)
extern void sub_0013F900_gen(void);
void sub_0013F900(void)
{
    static unsigned long seen;
    unsigned long n = __atomic_add_fetch(&seen, 1, __ATOMIC_RELAXED);
    if (n <= 5 || !(n & (n - 1))) {
        uint32_t b = ARG(1);
        fprintf(stderr, "[ADXT] buffer inconsistent (%d) from %08X, thread %lu%s, %lu time(s): %08X",
                (int)ARG(2), ARG(0), (unsigned long)GetCurrentThreadId(),
                t_turn ? " in its turn" : "", n, b);
        if (xbox_guest_readable(b, 36u)) {
            const uint32_t *w = (const uint32_t *)GUEST(b);
            fprintf(stderr, ": data %d, room %d, write %d, read %d, size %d",
                    (int)w[3], (int)w[4], (int)w[5], (int)w[6], (int)w[8]);
        }
        fprintf(stderr, "%s\n", on() ? "; going on" : "");
        fflush(stderr);
    }
    if (!on() && !stress()) { sub_0013F900_gen(); return; }
    cdecl_return();
}
#endif

/* ---- the turn, once a vblank -------------------------------------------------- */

static void minute_line(void)
{
    static long long said;
    static unsigned long last;
    long long now = adxl_now_us();
    if (!said) said = now;
    if (now - said < 60000000) return;
    said = now;
    if (s_lock.waits != last) {
        char line[256];
        last = s_lock.waits;
        if (xbox_adx_lock_line(line, sizeof line)) fprintf(stderr, "[ADXT] %s\n", line);
    }
}

extern void sub_00141F10_gen(void);
void sub_00141F10(void)
{
    int took = 0;
    t_server = 1;
    if (on()) { minute_line(); took = take(); }
    if (stress() == 3) {
        static long long since;
        if (!since) since = adxl_now_us();
        if (adxl_now_us() - since > ADX_STRESS_STOP_US) {
            fprintf(stderr, "[ADXT] JSRF_ADX_STRESS=3: the music thread stops here\n");
            xbox_guest_lock_drop();
            for (;;) usleep(100000);
        }
    }
    t_turn = 1;
    sub_00141F10_gen();         /* skips itself if a turn is under way */
    t_turn = 0;
    if (took) give();
}

/* ---- the game's calls that change a stream -------------------------------- */

/* Round sub_0013AA80 too (pause), which recomp_manual.c already wraps. */
int adx_call_enter(void) { return on() && stress() != 2 && take(); }
void adx_call_leave(int took) { if (took) give(); }

static struct { int set; uint32_t player, more[2]; char name[256]; } s_song;   /* stress: the last one started */
static uint32_t s_song_va;              /* and where its name is kept for the game to read */

static void locked(void (*gen)(void))
{
    int took = adx_call_enter();
    gen();
    adx_call_leave(took);
}
extern void sub_0013A6B0_gen(void);     /* stop: empties the buffers before it takes any lock */
void sub_0013A6B0(void) { locked(sub_0013A6B0_gen); }
extern void sub_0013AB80_gen(void);     /* destroy */
void sub_0013AB80(void) { locked(sub_0013AB80_gen); }
extern void sub_0013AC80_gen(void);     /* create */
void sub_0013AC80(void) { locked(sub_0013AC80_gen); }
extern void sub_0013AEB0_gen(void);     /* start a file: player, name, and up to two more */
void sub_0013AEB0(void)
{
    if (stress() == 1 || stress() == 2) {
        uint32_t name = ARG(2);
        size_t i;
        if (name != s_song_va) {
            s_song.player = ARG(1); s_song.more[0] = ARG(3); s_song.more[1] = ARG(4);
            char was[sizeof s_song.name];
            memcpy(was, s_song.name, sizeof was);
            for (i = 0; i + 1 < sizeof s_song.name && xbox_guest_readable(name + (uint32_t)i, 1); i++)
                if (!(s_song.name[i] = *(const char *)GUEST(name + i))) break;
            s_song.name[i] = 0;
            s_song.set = i > 0;
            if (strcmp(was, s_song.name))
                fprintf(stderr, "[ADXT] stress: the game started %s; it will be started again\n", s_song.name);
        }
    }
    locked(sub_0013AEB0_gen);
}

/* ---- stress: the restarts --------------------------------------------------- */

extern void sub_0004A8F0(void);         /* the game's operator new */
#pragma weak sub_0004A8F0

static uint32_t guest_call(void (*fn)(void), uint32_t from, int n, const uint32_t *args)
{
    uint32_t sv[7] = { g_eax, g_ecx, g_edx, g_ebx, g_esi, g_edi, g_esp }, ret;
    int top = g_fp_top;
    while (n--) { g_esp -= 4; ARG(0) = args[n]; }
    g_esp -= 4; ARG(0) = from;
    fn();
    ret = g_eax;
    g_eax = sv[0]; g_ecx = sv[1]; g_edx = sv[2]; g_ebx = sv[3];
    g_esi = sv[4]; g_edi = sv[5]; g_esp = sv[6];
    g_fp_top = top;
    return ret;
}

static __thread int t_restarting;
/* Once a frame, on the game's thread. */
void adx_stress_frame(void)
{
    static unsigned frames, next = 45, round;
    static unsigned long done;
    if ((stress() != 1 && stress() != 2) || !s_song.set || ++frames < next) return;
    if (!s_song_va) {
        const uint32_t size = sizeof s_song.name;
        if (sub_0004A8F0) s_song_va = guest_call(sub_0004A8F0, 0x0013AEB0u, 1, &size);
        if (!s_song_va) { s_song.set = 0; fprintf(stderr, "[ADXT] stress: no memory for the name\n"); return; }
    }
    memcpy(GUEST(s_song_va), s_song.name, sizeof s_song.name);
    { const uint32_t a[4] = { s_song.player, s_song_va, s_song.more[0], s_song.more[1] };
      t_restarting = 1;
      guest_call(sub_0013AEB0, 0x0013AEB0u, 4, a);
      t_restarting = 0; }
    frames = 0;
    next = 10 + ++round % 50;
    if (++done % 25 == 0) fprintf(stderr, "[ADXT] stress: %lu restarts\n", done);
}
/* In a restart, as the stream's file is closed and just before its buffers
 * are emptied: wait for a turn to be under way. Closing takes that long by
 * itself on a slow machine. With the calls locked there can be none, and
 * this only costs its 40 ms. */
void xbox_adx_stress_close(void)
{
    int i, held;
    if (!t_restarting) return;
    held = xbox_guest_lock_drop();
    for (i = 0; i < 40 && !*(volatile uint32_t *)GUEST(TURN_FLAG); i++) usleep(1000);
    xbox_guest_lock_retake(held);
}

/* ---- what the engine asks ------------------------------------------------ */

int xbox_adx_wait_begin(void) { return adxl_wait_begin(&s_lock, adxl_me()); }
void xbox_adx_wait_end(int count)
{
    adxl_wait_end(&s_lock, adxl_me(), t_server, count);
    if (count > 0 && adxl_mine(&s_lock, adxl_me())) s_holder = GetCurrentThreadId();
}
int xbox_adx_in_turn(void) { return t_turn; }

/* One line on the lock, for the log and the freeze report. 0 if it was
 * never used. Takes no lock: whoever holds it may be what is being asked
 * about, and a number out of step with the next does no harm here. */
int xbox_adx_lock_line(char *out, size_t n)
{
    if (!s_lock.takes) return 0;
    if (s_lock.owner)
        snprintf(out, n, "lock%s: thread %lu inside, count %d; %lu waits, %.1f ms in all, worst "
                         "%.1f ms; %lu given by another thread", s_lock.jammed ? " (given up on)" : "",
                 s_holder, s_lock.depth, s_lock.waits, (double)s_lock.wait_total_us / 1000.0,
                 (double)s_lock.wait_worst_us / 1000.0, s_lock.cross);
    else
        snprintf(out, n, "lock%s: free; %lu waits, %.1f ms in all, worst %.1f ms; %lu given by "
                         "another thread", s_lock.jammed ? " (given up on)" : "",
                 s_lock.waits, (double)s_lock.wait_total_us / 1000.0,
                 (double)s_lock.wait_worst_us / 1000.0, s_lock.cross);
    return 1;
}

/* What the player is told, for 20 seconds after the lock failed. */
int xbox_adx_lock_notice(char *out, size_t n)
{
    long long at = __atomic_load_n(&s_jammed_us, __ATOMIC_ACQUIRE);
    if (!at || adxl_now_us() - at > 20000000) return 0;
    snprintf(out, n, "THE MUSIC HAS STOPPED WORKING. SAVE, THEN RESTART THE GAME");
    return 1;
}

#else   /* a build without the wraps: nothing to hold, nothing to let go */

int  xbox_adx_wait_begin(void) { return 0; }
void xbox_adx_wait_end(int count) { (void)count; }
int  xbox_adx_in_turn(void) { return 0; }
int  xbox_adx_lock_line(char *out, size_t n) { (void)out; (void)n; return 0; }
int  xbox_adx_lock_notice(char *out, size_t n) { (void)out; (void)n; return 0; }
void xbox_adx_stress_close(void) { }
int  adx_call_enter(void) { return 0; }
void adx_call_leave(int took) { (void)took; }
int  adx_buffer_enter(void) { return 0; }
void adx_buffer_leave(int took) { (void)took; }
void adx_stress_frame(void) { }

#endif
