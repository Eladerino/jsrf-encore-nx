/* Appended by run.py after the cuts from src/kernel/kernel_bridge.c, and
 * linked with port/adx_lock.c: a model of the music library, and a music and
 * a game thread that use it. Guest calls push a return address and the callee
 * pops it, as generated code does. */
#include <signal.h>

RECOMP_TLS uint32_t g_ecx, g_edx, g_ebx, g_esi, g_edi;
RECOMP_TLS int g_fp_top;

#define GUEST_BYTES (4u << 20)
#define TURN_CS   0x00022000u       /* the music thread's own */
#define GAME_CS   0x00022100u       /* the game thread's own */
#define SHARED_CS 0x00023000u       /* both enter it: DirectSound's */
#define BUF       0x00025000u
#define NAME      0x00026000u
#define ZERO64    0x00026100u       /* a timeout of zero */
#define NEW_BLOCK 0x00027000u
#define SIZE      4096u

static uint8_t *g_guest;
#define G32(va) (*(volatile uint32_t *)(g_guest + (va)))
#define FLAG    G32(ADX_TURN_FLAG)
#define DATA    G32(BUF + 12)
#define ROOM    G32(BUF + 16)

static int failures;
#define CHECK(cond, what) do { if (cond) printf("  ok   %s\n", what); \
    else { printf("  FAIL %s\n", what); failures++; } } while (0)

int xbox_game_is_held(void) { return 0; }
size_t g_xbox_total_ram = GUEST_BYTES;
uint8_t g_xbox_page_taken[XBOX_GUEST_MAX_PAGES / 8u];
int xbox_adx_lock_line(char *out, size_t n);
int xbox_adx_lock_notice(char *out, size_t n);
void adx_stress_frame(void);

/* ---- calls ------------------------------------------------------------------ */
static int s_unbalanced;
static uint32_t call(void (*fn)(void), int n, uint32_t a, uint32_t b, uint32_t c)
{
    const uint32_t args[3] = { a, b, c };
    uint32_t sp = g_esp;
    int i;
    for (i = n; i-- > 0; ) { g_esp -= 4; G32(g_esp) = args[i]; }
    g_esp -= 4; G32(g_esp) = 0x00012345u;
    fn();
    if (g_esp != sp - 4u * (uint32_t)n) s_unbalanced++;
    g_esp = sp;
    return g_eax;
}
#define CALL(fn) call(fn, 0, 0, 0, 0)
static uint32_t arg(int n) { return G32(g_esp + 4u * (uint32_t)n); }
static void ret(void) { g_esp += 4; }

static void b_enter(void) { xbox_RtlEnterCriticalSection(XBOX_TO_NATIVE(STACK_ARG(0))); }
static void b_nothing(void) { }
static void b_sleep(void) { usleep(500); }
static void kernel(ULONG ordinal, void (*bridge)(void), uint32_t a0, uint32_t a2)
{
    g_esp -= 32;
    G32(g_esp) = a0; G32(g_esp + 8) = a2; G32(g_esp + 16) = a2;
    dispatch(ordinal, bridge);
    g_esp += 32;
}
static void enter(uint32_t cs) { kernel(277, b_enter, cs, 0); }
static void leave(uint32_t cs) { xbox_RtlLeaveCriticalSection(XBOX_TO_NATIVE(cs)); }
static void section(uint32_t cs) { enter(cs); leave(cs); }

/* ---- the library, as described ---------------------------------------------- */
void sub_0013B0A0(void); void sub_0013B0E0(void); void sub_001437B0(void);
void sub_0013C460(void); void sub_0013C480(void); void sub_001434D0(void);
void sub_001434F0(void); void sub_0013F900(void); void sub_00141F10(void);
void sub_0013A6B0(void); void sub_0013AB80(void); void sub_0013AC80(void);
void sub_0013AEB0(void);

static int s_count, s_nested, s_buffer, s_read_pending;
static unsigned long s_turns, s_stops_dead;
void sub_0013B0A0_gen(void) { s_count++; ret(); }
void sub_0013B0E0_gen(void) { if (s_count) s_count--; ret(); }
void sub_001437B0_gen(void) { g_eax = (uint32_t)s_count; s_count = 0; ret(); }
void sub_0013C460_gen(void) { if (!s_nested++) CALL(sub_0013B0A0); ret(); }
void sub_0013C480_gen(void) { if (s_nested && !--s_nested) CALL(sub_0013B0E0); ret(); }
void sub_001434D0_gen(void) { s_buffer++; ret(); }
void sub_001434F0_gen(void) { s_buffer--; ret(); }
void sub_0013F900_gen(void) { s_stops_dead++; ret(); }     /* the real one never returns */

/* Takes sound out of the buffer, in two operations: how much is in it, then
 * the taking. What is in it and what is free must still add up. */
#if defined(JSRF_ADX_BUFFER_INLINED)
/* As the release builds' generated code has it: the pair is copied into the
 * two operations, and the build wraps those (adx_buffer_wraps.c). */
int adx_buffer_enter(void); void adx_buffer_leave(int took);
#define LOCK_BUFFER()   (s_buffer++)
#define UNLOCK_BUFFER() (s_buffer--)
#define HOLDER(name) static void name(void) { int t = adx_buffer_enter(); name##_gen(); adx_buffer_leave(t); }
#else
#define LOCK_BUFFER()   CALL(sub_001434D0)
#define UNLOCK_BUFFER() CALL(sub_001434F0)
#define HOLDER(name) static void name(void) { name##_gen(); }
#endif
static uint32_t s_have, s_want;             /* the music thread's own */
static void look_gen(void) { LOCK_BUFFER(); s_have = DATA; UNLOCK_BUFFER(); ret(); }
HOLDER(look)
static void take_gen(void)
{
    uint32_t room, n = s_want;
    LOCK_BUFFER();
    room = ROOM;
    if (s_have + room != SIZE) call(sub_0013F900, 2, BUF, 1, 0);
    else { if (n > s_have) n = s_have; DATA = s_have - n; ROOM = room + n; }
    UNLOCK_BUFFER();
    ret();
}
HOLDER(take)
static void take_out(uint32_t n)
{
    s_want = n;
    CALL(look);
    section(TURN_CS);
    CALL(take);
}
void sub_00141F10_gen(void)
{
    int i;
    if (FLAG) { ret(); return; }
    FLAG = 1;
    s_turns++;
    s_read_pending = 0;                 /* a read that was asked for ends here */
    CALL(sub_0013C460);
    for (i = 0; i < 4; i++) take_out(64);
    section(SHARED_CS);                 /* the game's thread may hold this one */
    CALL(sub_0013C480);
    FLAG = 0;
    ret();
}
/* Empties the buffer before it takes any lock. In one step here: the turn
 * could come between two of them on the console as well, so it is not what
 * went wrong. */
void sub_0013A6B0_gen(void)
{
    kernel(187, b_nothing, 0, 0);       /* closes the file */
    section(GAME_CS);
    DATA = 0; ROOM = SIZE;
    CALL(sub_0013B0A0); CALL(sub_0013B0E0);
    ret();
}
/* Stops, asks for a read, waits for it with sleeps of zero, and fills. */
static unsigned long s_starts, s_reads_lost;
void sub_0013AEB0_gen(void)
{
    uint32_t n;
    int i;
    call(sub_0013A6B0, 1, arg(1), 0, 0);
    s_read_pending = 1;
    for (i = 0; s_read_pending && i < 3000; i++) kernel(99, b_nothing, 0, ZERO64);
    if (s_read_pending) s_reads_lost++;
    CALL(sub_0013C460); CALL(sub_0013B0A0);
    ROOM = 0; DATA = SIZE;
    n = CALL(sub_001437B0);             /* as often as held, and back again */
    while (n--) CALL(sub_0013B0A0);
    CALL(sub_0013B0E0); CALL(sub_0013C480);
    s_starts++;
    ret();
}
void sub_0013AB80_gen(void) { call(sub_0013A6B0, 1, arg(1), 0, 0); ret(); }
void sub_0013AC80_gen(void) { section(GAME_CS); ret(); }
void sub_0004A8F0(void) { g_eax = NEW_BLOCK; ret(); }

/* ---- the threads -------------------------------------------------------------- */
static void guest_thread(int n, int priority)
{
    static KThreadState slots[4];
    t_kthread = &slots[n];
    g_esp = 0x00010000u + 0x1000u * (uint32_t)n;
    SetThreadPriority(GetCurrentThread(), priority);
}

static int s_stop;
static int stopping(void) { return __atomic_load_n(&s_stop, __ATOMIC_RELAXED); }
static void *music(void *arg)
{
    guest_thread(1, THREAD_PRIORITY_ABOVE_NORMAL);
    xbox_guest_lock_acquire();
    while (!stopping()) {
        CALL(sub_00141F10);
        /* waits for the next vblank inside the lock, as the library does */
        CALL(sub_0013B0A0);
        kernel(159, b_sleep, 0, 0);
        CALL(sub_0013B0E0);
    }
    xbox_guest_lock_release();
    return NULL;
}

static unsigned long s_frames;
static void frame(void)
{
    s_frames++;
    enter(SHARED_CS);                       /* a sound call: inside the section, */
    if (s_frames % 5 == 0) call(sub_0013A6B0, 1, BUF, 0, 0);    /* and wants the lock */
    leave(SHARED_CS);
    if (s_frames % 7 == 0) call(sub_0013AEB0, 3, BUF, NAME, 0);
    if (s_frames % 11 == 0) call(sub_0013AB80, 1, BUF, 0, 0);
    if (s_frames % 13 == 0) call(sub_0013AC80, 1, 0, 0, 0);
    adx_stress_frame();
    xbox_guest_lock_yield_now();
    kernel(99, b_sleep, 0, 0);
}

/* A guest thread that ends inside the lock: by its call to end, or by
 * returning from its routine. */
static void ends(void) { CALL(sub_0013B0A0); kernel(258, b_nothing, 0, 0); }
static void returns(void) { CALL(sub_0013B0A0); }
static void *ends_inside(void *arg)
{
    guest_thread(2, THREAD_PRIORITY_NORMAL);
    bridge_run_worker(arg ? returns : ends, 0, 0);
    return NULL;
}

/* A read off a slow card, inside the lock: it is not let go. */
static int s_read_kept;
static void b_slow_read(void)
{
    char line[256];
    usleep(60000);
    s_read_kept = xbox_adx_lock_line(line, sizeof line) && strstr(line, "inside, count 1");
}

static void stuck(int sig)
{
    char line[256] = "";
    (void)sig;
    xbox_adx_lock_line(line, sizeof line);
    fprintf(stderr, "STUCK after %lu frames, %lu turns, %lu starts; %s\n", s_frames, s_turns, s_starts, line);
    _exit(2);
}

int main(int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "real";
    int real = strcmp(what, "old") && strcmp(what, "rules"), three = !strcmp(what, "stress3");
    unsigned long want = !strncmp(what, "stress", 6) ? 700 : 2500, at_stop, i;
    char line[256];
    pthread_t m, e;

    g_guest = calloc(1, GUEST_BYTES);
    g_xbox_mem_offset = (ptrdiff_t)g_guest;
    strcpy((char *)g_guest + NAME, "BGM/SONG.ADX");
    ROOM = SIZE;
    signal(SIGALRM, stuck);
    alarm(60);
    guest_thread(0, THREAD_PRIORITY_NORMAL);
    printf("adx_music %s\n", what);

    pthread_create(&m, NULL, music, NULL);
    xbox_guest_lock_acquire();
    for (i = 0; i < want; i++) frame();
    if (three) {
        /* The music thread is inside for good by now, or soon. */
        while (!xbox_adx_lock_notice(line, sizeof line)) frame();
        at_stop = s_frames;
        for (i = 0; i < 200; i++) frame();
        CHECK(s_frames == at_stop + 200, "with the music thread stuck the game goes on");
        CHECK(strlen(line) > 0 && strlen(line) < 96, "and the player is told");
        printf("  %s\n", line);
        xbox_guest_lock_release();
        printf("  %lu frames, %lu turns, %lu starts\n", s_frames, s_turns, s_starts);
        return failures ? 1 : 0;            /* its thread is never coming back */
    }
    __atomic_store_n(&s_stop, 1, __ATOMIC_RELAXED);
    xbox_guest_lock_release();
    pthread_join(m, NULL);

    CHECK(s_turns > 100 && s_starts > 50, "both threads got through their work");
    CHECK(s_unbalanced == 0, "every call left the guest stack as it should");
    if (real && strcmp(what, "stress2"))    /* where the start holds the lock as it waits */
        CHECK(s_reads_lost == 0, "every read a start waited for was finished in a turn");
    if (real) {
        xbox_guest_lock_acquire();
        CHECK(CALL(sub_001437B0) == 0 && xbox_adx_lock_line(line, sizeof line) && strstr(line, "lock: free"),
              "the lock is free at the end");
        CHECK(!strstr(line, "given up"), "and was never given up on");
        printf("  %s\n", line);
        xbox_guest_lock_release();
        for (i = 0; i < 2; i++) {
            pthread_create(&e, NULL, ends_inside, i ? &e : NULL); pthread_join(e, NULL);
            xbox_adx_lock_line(line, sizeof line);
            CHECK(strstr(line, "lock: free"), i ? "so does one that returns inside it"
                                                : "a thread that ends inside it leaves it free");
        }
        xbox_guest_lock_acquire();
        CALL(sub_0013B0A0); kernel(219, b_slow_read, 0, 0); CALL(sub_0013B0E0);
        xbox_guest_lock_release();
        CHECK(s_read_kept, "a file read keeps it");
    }
    printf("  %lu frames, %lu turns, %lu starts, turn broken into %lu times\n",
           s_frames, s_turns, s_starts, xbox_adx_turn_breaks());
    return failures ? 1 : 0;
}
