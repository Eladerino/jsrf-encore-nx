/*
 * jsrf_switch.c -- the engine inside the Switch .nro.
 *
 * hbmenu (title takeover) loads the .nro and calls its main (main.c),
 * which comes here. The layout on the SD card:
 *
 *   sdmc:/switch/jsrf-encore/
 *     jsrf-encore.nro         this program
 *     game/                   default.xbe and Media/, or one .iso the
 *                             first launch unpacks into the folder
 *     save/                   the cache and the disk images
 *     settings                key=value lines, as on the other launchers
 *     Logs/last-run.log       this run's log (the four before it:
 *                               previous-run.log ... previous-run.4.log)
 *     tmp/                    TMPDIR (the platform layer's temp files)
 *
 * Up to v0.5.7 the folder was sdmc:/switch/jsrf-unleashed/; the first
 * launch moves what is there into the new one (move_old_folder below).
 *
 * What the desktop launchers and the Android glue do before the engine
 * starts is done here: the environment (as the binary is loaded), the
 * log, the folders, the disc-image unpack. Then host_main runs on a
 * thread with a 16 MB stack.
 *
 * Launch must be title takeover (hold R while starting a game in
 * hbmenu). Applet mode does not hint the process-memory syscalls the
 * guest memory is built on, and its memory pool is too small besides;
 * that is checked first and said on screen, in plain words, rather
 * than failing later inside the engine.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <sys/iosupport.h>
#include <switch.h>
#if defined(JSRF_DEKO3D)
#include "nv2a_dk.h"
#define JSRF_SCALE_ENV "RECOMP_DK_SCALE"
#else
#define JSRF_SCALE_ENV "RECOMP_GL_SCALE"
#endif
#include "xiso.h"
#include "../xbe_check.h"

/* Thread pointer in TPIDR_EL0 (JSRF_TP_EL0, set by CMakeLists.txt when the
 * compiler takes -mtp=tpidr_el0).
 *
 * libnx builds everything with -mtp=soft: every __thread access calls
 * __aarch64_read_tp, which loads the newlib thread pointer from slot 0x1F8
 * of the Horizon TLS block (tpidrro_el0). The guest's x86 registers are
 * __thread, and the profile put 8-11% of the game thread in that call.
 * Compiled with -mtp=tpidr_el0 the access is one mrs instead. TPIDR_EL0 is
 * the EL0-writable thread register, which the kernel saves and restores
 * per thread and nothing in libnx uses; this copies the same pointer into
 * it, so the offsets are unchanged. Every thread has to do that before it
 * runs this code: the main thread in userAppInit (before constructors),
 * every other one through the threadCreate wrapper (-Wl,--wrap) that all
 * of libnx's thread creation goes through, pthreads and SDL included. A
 * thread that missed it would fault near address 0, not run on silently. */
#ifdef JSRF_TP_EL0
static inline void tp_publish(void)
{
    uint64_t tp = *(uint64_t *)((uint8_t *)armGetTls() + 0x1F8);
    __asm__ volatile("msr tpidr_el0, %0" : : "r"(tp));
}

void userAppInit(void)
{
    tp_publish();
}

Result __real_threadCreate(Thread *t, ThreadFunc entry, void *arg,
                           void *stack_mem, size_t stack_sz, int prio,
                           int cpuid);

typedef struct { ThreadFunc entry; void *arg; } TpStart;

#if defined(JSRF_GUEST_REGS_IN_CPU)
/* FIX2: threads created straight through libnx (this wrapper exists
 * for them) start through the register seam too, like the
 * Win32-compat trampoline's threads. */
static void *tp_entry_adapter(void *v)
{
    TpStart *t = (TpStart *)v;
    t->entry(t->arg);
    return NULL;
}
#endif

static void tp_thread_entry(void *p)
{
    TpStart s = *(TpStart *)p;
    free(p);
    tp_publish();
#if defined(JSRF_GUEST_REGS_IN_CPU)
    jsrf_guest_regs_call(tp_entry_adapter, &s);
#else
    s.entry(s.arg);
#endif
}

Result __wrap_threadCreate(Thread *t, ThreadFunc entry, void *arg,
                           void *stack_mem, size_t stack_sz, int prio,
                           int cpuid)
{
    TpStart *s = malloc(sizeof *s);
    Result rc;
    if (!s)
        return MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    s->entry = entry;
    s->arg = arg;
    rc = __real_threadCreate(t, tp_thread_entry, s, stack_mem, stack_sz,
                             prio, cpuid);
    if (R_FAILED(rc))
        free(s);
    return rc;
}
#endif

#ifndef JSRF_VERSION
#define JSRF_VERSION "dev"
#endif
#ifndef JSRF_BUILD_DATE
#define JSRF_BUILD_DATE "unknown"
#endif
#ifndef JSRF_BUILD_COMMIT
#define JSRF_BUILD_COMMIT "unknown"
#endif

/* The in-game menu's About box asks the port for its version
 * (src/menu/menu_sdl.cpp, which holds only a weak reference). */
const char *recomp_version(void) { return JSRF_VERSION; }

/* libnx configuration, overridden by giving the weak symbols strong
 * definitions here (the same route the other Switch recomp ports
 * take):
 *
 * - AppletType_Application: only the starting value. Under hbloader,
 *   envSetup replaces it with the type the loader reports, so this
 *   matters only for a loader that reports none.
 * - Heap size 0: libnx sizes the heap itself; the engine's guest
 *   backing and its own allocations want everything available.
 * - The nv services transfer-memory area raised from the 8 MiB
 *   default: the GL driver spends it per texture record, and a
 *   texture-heavy title exhausts 8 MiB after a few thousand creates.
 * - A 16 KiB exception stack, so a fault report is not itself
 *   limited by the small default.
 *
 * The types match libnx's own weak definitions exactly: the applet
 * type and the transfer-memory size are 32-bit; the heap size and
 * the exception stack size are 64-bit. A narrower definition here
 * would leave the runtime reading the neighbouring bytes as the
 * value's high half. */
u32 __nx_applet_type = AppletType_Application;
u64 __nx_heap_size = 0;
u32 __nx_nv_transfermem_size = 32u << 20;
__attribute__((aligned(16))) u8 __nx_exception_stack[0x4000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

#define SWITCH_BASE "sdmc:/switch/jsrf-encore"

/* ---- crash report ---------------------------------------------------
 *
 * Horizon has no signals, so the engine's crash handler is not built
 * here; a fault comes to libnx's exception handler instead, on the
 * exception stack above, and libnx stops the process when it returns.
 * This writes what a fault needs into the log first: where (pc and lr,
 * also as offsets into this .nro, which is what addr2line and a
 * disassembly of the .elf take), what was touched (far, and as a guest
 * address when it falls inside the guest's 4 GB), the registers, and
 * the frame-pointer chain.
 *
 * The fault may have been inside the C library holding a lock, so
 * nothing here goes through stdio or malloc: digits are formatted by
 * hand and written to the log's descriptor directly. A frame pointer
 * is only followed after svcQueryMemory says its page is mapped and
 * readable; a second fault in here would end the report. */
extern ptrdiff_t xbox_GetMemoryOffset(void);

/* The log file (open_log below). A crash report writes to it directly,
 * past the buffer and its locks; before the log is open, to stderr. */
static int s_log_fd = -1;
static void log_drain_final(void);

/* Where this .nro is loaded. __start__ is no use for this: the linker
 * script defines it as an absolute 0, which no relocation moves, so it
 * reads 0 at run time. The code segment comes first in the image, so the
 * region holding any function in it starts at the module base. */
static u64 module_base(void)
{
    static u64 base;
    MemoryInfo mi;
    u32 pi;
    if (!base && R_SUCCEEDED(svcQueryMemory(&mi, &pi, (u64)(uintptr_t)&module_base)))
        base = mi.addr;
    return base;
}

static void crash_puts(const char *s)
{
    size_t n = 0;
    while (s[n]) n++;
    while (n) {
        ssize_t w = write(s_log_fd >= 0 ? s_log_fd : 2, s, n);
        if (w <= 0) return;
        s += w;
        n -= (size_t)w;
    }
}

static void crash_hex(const char *label, u64 v)
{
    char b[48];
    int i = 0, d;
    while (label[i] && i < 24) { b[i] = label[i]; i++; }
    b[i++] = '0'; b[i++] = 'x';
    for (d = 60; d >= 0; d -= 4) b[i++] = "0123456789abcdef"[(v >> d) & 0xF];
    b[i] = 0;
    crash_puts(b);
}

/* "  pc 0x...  (nro+0x...)" when the address is inside this module. */
static void crash_code(const char *label, u64 a)
{
    u64 base = module_base();
    crash_hex(label, a);
    if (base && a >= base && a < base + 0x10000000ull)   /* a generous bound on .nro size */
        crash_hex("  (nro+", a - base), crash_puts(")");
    crash_puts("\n");
}

static int crash_readable(u64 a)
{
    MemoryInfo mi;
    u32 pi;
    if (a & 0xF) return 0;
    if (R_FAILED(svcQueryMemory(&mi, &pi, a))) return 0;
    return (mi.perm & Perm_R) && (mi.type & MemState_Type) != MemType_Unmapped
           && a + 16 <= mi.addr + mi.size;
}

void __libnx_exception_handler(ThreadExceptionDump *ctx)
{
    static const struct { u32 code; const char *name; } k_desc[] = {
        { ThreadExceptionDesc_InstructionAbort, "instruction abort" },
        { ThreadExceptionDesc_MisalignedPC, "misaligned pc" },
        { ThreadExceptionDesc_MisalignedSP, "misaligned sp" },
        { ThreadExceptionDesc_SError, "SError" },
        { ThreadExceptionDesc_BadSVC, "bad SVC" },
        { ThreadExceptionDesc_Trap, "trap" },
        { ThreadExceptionDesc_Other, "data abort or other" },
    };
    const char *what = "unknown";
    size_t i;
    for (i = 0; i < sizeof k_desc / sizeof k_desc[0]; i++)
        if (k_desc[i].code == ctx->error_desc) what = k_desc[i].name;

    log_drain_final();
    crash_puts("\n[CRASH] ");
    crash_puts(what);
    crash_hex(" (desc ", ctx->error_desc);
    crash_hex(", esr ", ctx->esr);
    crash_puts(")\n");
    crash_code("[CRASH] pc ", ctx->pc.x);
    crash_code("[CRASH] lr ", ctx->lr.x);
    crash_hex("[CRASH] sp ", ctx->sp.x);
    crash_hex("  fp ", ctx->fp.x);
    crash_puts("\n");
    crash_hex("[CRASH] far ", ctx->far.x);
    {
        u64 g = ctx->far.x - (u64)xbox_GetMemoryOffset();
        if (xbox_GetMemoryOffset() && g < 0x100000000ull)
            crash_hex("  = guest ", g);
    }
    crash_puts("\n");
    for (i = 0; i < 29; i++) {
        char l[12] = "[CRASH] x";
        l[9] = (char)('0' + i / 10);
        l[10] = (char)('0' + i % 10);
        l[11] = 0;
        crash_hex(l, ctx->cpu_gprs[i].x);
        crash_puts(i % 2 ? "\n" : "  ");
    }
    crash_puts("\n[CRASH] frames (from fp):\n");
    {
        u64 fp = ctx->fp.x;
        for (i = 0; i < 32 && crash_readable(fp); i++) {
            const u64 *f = (const u64 *)(uintptr_t)fp;
            if (!f[1]) break;
            crash_code("[CRASH]   ", f[1]);
            if (f[0] <= fp) break;   /* the chain only grows upward */
            fp = f[0];
        }
    }
    crash_puts("[CRASH] end of report\n");
}

static void mkdir_p(const char *path)
{
    char buf[1024];
    char *p;
    snprintf(buf, sizeof buf, "%s", path);
    for (p = buf + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(buf, 0755); *p = '/'; }
    mkdir(buf, 0755);
}

/* The custom tracks folder gets a note on first run: what belongs
 * there (the menu's CUSTOM TRACKS section reads the folder). Written
 * once; a folder the user has taken over is left alone. */
static void drop_custom_tracks_readme(const char *dir)
{
    char path[1100];
    FILE *f;
    snprintf(path, sizeof path, "%s/README.txt", dir);
    f = fopen(path, "r");
    if (f) { fclose(f); return; }
    f = fopen(path, "w");
    if (!f) return;
    fputs(
"Custom tracks for JSRF Encore\n"
"\n"
"Put .adx files in this folder. They show up in the menu, under\n"
"Music, in the CUSTOM TRACKS section, the next time you open it.\n"
"\n"
"Only real CRI ADX files work. The game decodes ADX itself, so an\n"
"MP3 renamed to .adx will not play, and can raise the game's disc\n"
"error. Convert your audio to ADX first. VGAudio (the VGAudioCli\n"
"command line tool) encodes ADX and can write loop points.\n"
"\n"
"Loops come from the file itself, so set the loop when you convert;\n"
"looping the whole track is the usual choice. Match the game's own\n"
"files: 44.1 kHz, stereo, unencrypted.\n"
"\n"
"A pick plays through the game's own music changer, riding on the\n"
"SET 01A stream, and lasts until the game changes the music itself.\n"
"\n"
"The name shown for a track (the NOW PLAYING banner) is the file\n"
"name with the .adx removed and underscores shown as spaces, so\n"
"name the file what you want shown.\n",
        f);
    fclose(f);
}

/* Logs/last-run.log, the four before it kept as previous-run.log
 * through previous-run.4.log.
 *
 * stdout and stderr (descriptors 1 and 2) are pointed at a device of
 * this file's own, so every write lands in memory and a thread moves it
 * to the card four times a second. Writing each line straight to the
 * card cost an IPC round trip to the file system per fprintf (stderr is
 * unbuffered, and the engine flushes after most lines besides): sampled
 * on the title screen, the game thread spent about a fifth of its time
 * in those calls and another fifth queued on the stream's lock behind
 * them, and the GPU thread an eighth. Both streams share one buffer, so
 * the lines stay in the order they were written.
 *
 * Two buffers: the flusher swaps them and writes the full one while the
 * engine fills the other. A buffer that fills before the flusher comes
 * round is written by the thread that filled it. A crash report drains
 * what is buffered before it writes, and then writes straight through
 * (log_direct below), as does ExitProcess. What a hard freeze can lose
 * is the last quarter second; log_direct=1 in options.txt writes every
 * line to the card as before, for chasing one.
 *
 * rename() on Horizon refuses an existing destination, hence the remove. */
#define LOG_BUF (256u << 10)
static char s_logbuf[2][LOG_BUF];
static size_t s_loglen;
static int s_logcur;
static volatile int s_log_direct;
static Mutex s_log_mu, s_log_io;   /* taken in that order */

static void log_out(const char *p, size_t n)
{
    while (n) {
        ssize_t w = write(s_log_fd, p, n);
        if (w <= 0) return;
        p += w;
        n -= (size_t)w;
    }
}

static ssize_t log_write_r(struct _reent *r, void *fd, const char *p, size_t n)
{
    (void)r; (void)fd;
    if (s_log_direct) {
        mutexLock(&s_log_io);
        log_out(p, n);
        mutexUnlock(&s_log_io);
        return (ssize_t)n;
    }
    mutexLock(&s_log_mu);
    if (s_loglen + n > LOG_BUF) {
        mutexLock(&s_log_io);
        log_out(s_logbuf[s_logcur], s_loglen);
        s_loglen = 0;
        if (n > LOG_BUF) { log_out(p, n); n = 0; }
        mutexUnlock(&s_log_io);
    }
    memcpy(s_logbuf[s_logcur] + s_loglen, p, n);
    s_loglen += n;
    mutexUnlock(&s_log_mu);
    return (ssize_t)n;
}

static const devoptab_t dotab_log = {
    .name    = "jsrflog",
    .write_r = log_write_r,
};

/* Move what is buffered to the card. */
static void log_drain(void)
{
    int b;
    size_t n;
    if (s_log_fd < 0) return;
    mutexLock(&s_log_mu);
    b = s_logcur;
    n = s_loglen;
    s_logcur ^= 1;
    s_loglen = 0;
    mutexLock(&s_log_io);
    mutexUnlock(&s_log_mu);
    log_out(s_logbuf[b], n);
    mutexUnlock(&s_log_io);
}

/* From the exception handler and on the way out: no waiting on a lock
 * the faulting thread may hold, and every later write goes straight to
 * the card. */
static void log_drain_final(void)
{
    int mu, io;
    if (s_log_fd < 0) return;
    s_log_direct = 1;
    mu = mutexTryLock(&s_log_mu);
    io = mutexTryLock(&s_log_io);
    log_out(s_logbuf[s_logcur], s_loglen);
    s_loglen = 0;
    if (io) mutexUnlock(&s_log_io);
    if (mu) mutexUnlock(&s_log_mu);
}

void sw_log_flush(void);
void sw_log_flush(void)
{
    fflush(NULL);
    log_drain_final();
}

static Thread s_log_thread;
static volatile int s_log_stop;
static int s_log_thread_up;

static void log_flusher(void *arg)
{
    (void)arg;
    while (!s_log_stop) {
        svcSleepThread(250000000ull);
        log_drain();
    }
}

/* For an early, explained exit (no game files): the flusher is joined
 * rather than left writing to the card while the runtime unmounts it. */
static void stop_log_flusher(void)
{
    if (!s_log_thread_up) return;
    s_log_stop = 1;
    threadWaitForExit(&s_log_thread);
    threadClose(&s_log_thread);
    s_log_thread_up = 0;
}

static char s_logs_dir[1024];   /* <base>/Logs, for the profiler's file */

static void open_log(const char *data)
{
    char logs[1024], last[1100], prev[1100], prev2[1100], prev3[1100], prev4[1100];
    const char *d = getenv("JSRF_LOG_DIRECT");
    snprintf(logs, sizeof logs, "%s/Logs", data);
    snprintf(s_logs_dir, sizeof s_logs_dir, "%s", logs);
    /* No log unless options.txt says log=1 (JSRF_LOG defaults to 0
     * in k_env). Off, nothing is created or written for logging and
     * stdio keeps its default destination, so output is discarded; a
     * crash then leaves no log behind. */
    { const char *l = getenv("JSRF_LOG"); if (!l || !atoi(l)) return; }
    mkdir_p(logs);
    snprintf(last, sizeof last, "%s/last-run.log", logs);
    snprintf(prev, sizeof prev, "%s/previous-run.log", logs);
    snprintf(prev2, sizeof prev2, "%s/previous-run.2.log", logs);
    snprintf(prev3, sizeof prev3, "%s/previous-run.3.log", logs);
    snprintf(prev4, sizeof prev4, "%s/previous-run.4.log", logs);
    remove(prev4);
    rename(prev3, prev4);
    rename(prev2, prev3);
    rename(prev, prev2);
    rename(last, prev);
    s_log_fd = open(last, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (s_log_fd < 0)
        return;
    s_log_direct = d && atoi(d) > 0;
    fflush(stdout);
    fflush(stderr);
    devoptab_list[STD_OUT] = &dotab_log;
    devoptab_list[STD_ERR] = &dotab_log;
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    if (!s_log_direct
        && R_SUCCEEDED(threadCreate(&s_log_thread, log_flusher, NULL, NULL, 0x4000, 0x2C, -2))) {
        threadStart(&s_log_thread);
        s_log_thread_up = 1;
    }
    else
        s_log_direct = 1;
    atexit(log_drain_final);
    fprintf(stderr, "[SWITCH] log: %s\n", s_log_direct ? "written line by line (log_direct=1)"
                                                    : "buffered, written every 0.25 s");
}

/* key=value lines (the file the engine's F9/F10 keys write to as well). */
static int cfg_get_int(const char *file, const char *key, int def)
{
    char line[512];
    size_t kl = strlen(key);
    int v = def;
    FILE *f = fopen(file, "r");
    if (!f) return def;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, key, kl) && line[kl] == '=') v = atoi(line + kl + 1);
    fclose(f);
    return v;
}

/* The same settings as the other launchers'. Full screen always (the
 * .nro owns the display). The AC97 one matters on Horizon: the APU's
 * fault-trapping build relies on signal machinery the port does not
 * have, and the no-trap build is the one the Switch platform layer is
 * written for. */
static const char *const k_env[][2] = {
#if defined(JSRF_DEKO3D)
    { "RECOMP_USB", "1" }, { "RECOMP_GL", "0" }, { "RECOMP_PB_EXEC", "1" },
#else
    { "RECOMP_USB", "1" }, { "RECOMP_GL", "1" }, { "RECOMP_PB_EXEC", "1" },
#endif
    { "RECOMP_VBLANK", "1" }, { "RECOMP_AC97_READY_NOTRAP", "1" },
    { "RECOMP_TRACE_BUDGET", "0" }, { "RECOMP_GL_READBACK", "0" },
    { "RECOMP_FPS", "60" },
    { "RECOMP_ABI_RESTORE", "1" }, { "RECOMP_LOCK_IDLE", "1" },
    { "RECOMP_GL_CURTAIN", "skip" }, { "RECOMP_MUTE", "0" },
    { "RECOMP_WINDOW", "1" },
    { "RECOMP_FULLSCREEN", "1" },
    /* fast_gpu: on by default; it runs title, character select and
     * gameplay cleanly. fast_gpu=0 in options.txt turns it off. */
    { "RECOMP_NV2A_FLUSH_ACK", "1" },
    /* The run log: off unless options.txt says log=1 (the Developer
     * page's Log row writes that line). A player turns it on to send
     * a bug report; off, nothing is written to the card. */
    { "JSRF_LOG", "0" },
};

/* Set when the binary is loaded, before the runtime's own constructors
 * run (priority 101 comes first): some of them read these, and on a
 * computer the launcher has set them before the engine starts.
 * Anything already set wins.
 *
 * The console has no shell to set a variable in, so <base>/options.txt
 * stands in for one, in words a player can read: widescreen=1, scale=2,
 * '#' for a comment (the build writes one with every option listed). A
 * raw engine variable (RECOMP_..., JSRF_...) works there too, for the
 * rest. env.txt and env, the earlier names, are still read after it.
 * All of it is read first, so it wins over the defaults below and over
 * upstream's settings file. The SD card is mounted by the time
 * constructors run (libnx's __appInit). */

/* The friendly names. A switch the engine tests only for being set
 * (presence) is left unset by 0, not set to "0". */
static const struct { const char *name, *var; int presence; } k_opts[] = {
    { "widescreen",   "RECOMP_WIDESCREEN",   0 },
    { "stretch",      "JSRF_WIDE_STRETCH",   0 },
    { "scale",        JSRF_SCALE_ENV,          0 },
    { "aniso",        "RECOMP_GL_ANISO",     0 },
    { "fps",          "RECOMP_FPS",          0 },
    { "mute",         "RECOMP_MUTE",         0 },
    { "shader_cache", "RECOMP_SHADER_CACHE", 0 },
    { "profile",      "RECOMP_GL_PROFILE",   1 },
    { "sample",       "JSRF_SAMPLE",         0 },
    { "log_direct",   "JSRF_LOG_DIRECT",     0 },
    { "log",          "JSRF_LOG",            0 },
    { "clock_watch",  "JSRF_CLOCK_WATCH",    0 },
    { "clock_cpu",    "JSRF_CLOCK_CPU",      0 },
    { "clock_gpu",    "JSRF_CLOCK_GPU",      0 },
    { "clock_mem",    "JSRF_CLOCK_MEM",      0 },
    { "clock_floor",  "JSRF_CLOCK_FLOOR",    0 },
    { "save_backups", "JSRF_SAVE_BACKUPS",   0 },
    { "dkserver",     "JSRF_DKSERVER",       0 },
    { "fast_gpu",     "RECOMP_NV2A_FLUSH_ACK", 0 },
    { "nintendo_layout", "RECOMP_NINTENDO_LAYOUT", 0 },
#if defined(JSRF_DEKO3D)
    { "show_fps",     "RECOMP_DK_FPS",       0 },
    { "show_fps_ms",  "RECOMP_DK_FPS_MS",    0 },
    { "show_fps_drw", "RECOMP_DK_FPS_DRW",   0 },
#else
    { "show_fps",     "RECOMP_SHOW_FPS",     0 },
#endif
};

/* What the options files said, for the log (which is not open yet here). */
static char s_env_seen[768];
static int s_env_files;

static void opt_note(const char *fmt, const char *a, const char *b)
{
    size_t n = strlen(s_env_seen);
    snprintf(s_env_seen + n, sizeof s_env_seen - n, fmt, a, b);
}

/* ---- moving the pre-rename folder -----------------------------------
 *
 * Up to v0.5.7 everything lived in sdmc:/switch/jsrf-unleashed/. The
 * first launch of a build with the new name moves it all into
 * SWITCH_BASE, so saves, settings, custom tracks, the shader pack and
 * the game files the player put there carry over without them doing
 * anything.
 *
 * Each entry is moved with rename(), not copied. Both folders are on
 * the same SD card, so a rename only rewrites the directory entry: it
 * is instant even for several GB of game files, and there is never a
 * moment with two half copies or a deleted original. A rename that
 * Horizon refuses leaves the file where it was.
 *
 * Nothing in the new folder is ever replaced. When a name exists in
 * both, a folder is merged entry by entry and a file stays where it is
 * in the old folder, listed in the note left there. The one exception
 * is options.txt: the release zip ships a fresh one, but the player's
 * (which the menu writes) holds their settings, so the shipped copy is
 * set aside under another name and the player's moves in.
 *
 * A move cut short (power off, a crash) is picked up on the next
 * launch: whatever was moved is no longer in the old folder, and the
 * marker that ends the check is only written once a full pass is done.
 * .nro files are left alone, since one of them may be the program that
 * is running right now.
 *
 * This runs in the first constructor, before switch_env reads
 * options.txt, so the very first launch already reads the moved
 * settings. The log is not open yet, so what happened is kept here and
 * written to it from nv_switch_main. */
#define SWITCH_OLD_BASE "sdmc:/switch/jsrf-unleashed"
#define MOVE_NOTE       "MOVED-TO-JSRF-ENCORE.txt"
#define MOVE_DONE       SWITCH_BASE "/.moved-from-jsrf-unleashed"
#define MOVE_DEPTH_MAX  16

static char s_move_left[1536];  /* what stayed behind, one per line */
static int s_move_moved, s_move_kept, s_move_ran;

static int path_kind(const char *p)   /* 0 missing, 1 file, 2 folder */
{
    struct stat st;
    if (stat(p, &st)) return 0;
    return S_ISDIR(st.st_mode) ? 2 : 1;
}

static void move_keep(const char *rel, const char *why)
{
    size_t n = strlen(s_move_left);
    s_move_kept++;
    snprintf(s_move_left + n, sizeof s_move_left - n, "  %s (%s)\n", rel, why);
}

static int is_nro(const char *name)
{
    size_t l = strlen(name);
    return l > 4 && !strcasecmp(name + l - 4, ".nro");
}

static void move_tree(const char *from, const char *to, const char *rel, int depth)
{
    DIR *d;
    struct dirent *e;
    char **names = NULL;
    size_t count = 0, cap = 0, i;

    if (depth > MOVE_DEPTH_MAX) { move_keep(rel, "nested too deep"); return; }
    /* Names first, moves after: renaming entries out of a folder while
     * readdir walks it can make the walk skip some. */
    if (!(d = opendir(from))) { move_keep(rel, "could not open"); return; }
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (depth == 0 && (is_nro(e->d_name) || !strcmp(e->d_name, MOVE_NOTE))) continue;
        if (count == cap) {
            char **n = (char **)realloc(names, (cap = cap ? cap * 2 : 32) * sizeof *names);
            if (!n) break;
            names = n;
        }
        if (!(names[count] = strdup(e->d_name))) break;
        count++;
    }
    closedir(d);

    for (i = 0; i < count; i++) {
        char src[768], dst[768], sub[512];
        int sk, dk;
        snprintf(src, sizeof src, "%s/%s", from, names[i]);
        snprintf(dst, sizeof dst, "%s/%s", to, names[i]);
        snprintf(sub, sizeof sub, "%s%s%s", rel, *rel ? "/" : "", names[i]);
        sk = path_kind(src);
        dk = path_kind(dst);
        if (depth == 0 && dk == 1 && sk == 1 && !strcasecmp(names[i], "options.txt")) {
            const char *aside = SWITCH_BASE "/options-release-default.txt";
            if (!path_kind(aside) && !rename(dst, aside)) dk = 0;
        }
        if (!dk) {
            /* Checked afterwards, not just by rename's result: the entry
             * has to be at the new path and gone from the old one. */
            if (!rename(src, dst) && path_kind(dst) == sk && !path_kind(src))
                s_move_moved++;
            else
                move_keep(sub, "could not move");
        } else if (sk == 2 && dk == 2) {
            move_tree(src, dst, sub, depth + 1);
            rmdir(src);   /* only goes if the merge emptied it */
        } else {
            move_keep(sub, "the new folder already has one");
        }
        free(names[i]);
    }
    free(names);
}

__attribute__((constructor(101))) static void move_old_folder(void)
{
    FILE *f;
    if (path_kind(SWITCH_OLD_BASE) != 2 || path_kind(MOVE_DONE)) return;
    s_move_ran = 1;
    mkdir_p(SWITCH_BASE);
    move_tree(SWITCH_OLD_BASE, SWITCH_BASE, "", 0);

    if ((f = fopen(SWITCH_OLD_BASE "/" MOVE_NOTE, "w"))) {
        fputs("JSRF Unleashed NX is now called JSRF Encore, and its folder\n"
              "moved to sdmc:/switch/jsrf-encore/. Your saves, settings,\n"
              "custom tracks and game files were moved there automatically.\n"
              "\n"
              "Launch jsrf-encore.nro from the new folder from now on. If it\n"
              "is still in this folder, move it there first. .nro files are\n"
              "never moved for you, since one of them may have been running.\n", f);
        if (s_move_kept)
            fprintf(f, "\nThese stayed here, so check them before deleting this folder:\n%s",
                    s_move_left);
        else
            fputs("\nNothing else is left here, so this folder can be deleted.\n", f);
        fclose(f);
    }
    if ((f = fopen(MOVE_DONE, "w"))) {
        fputs("The move from sdmc:/switch/jsrf-unleashed/ is done. Delete this\n"
              "file to make the next launch check that folder again.\n", f);
        fclose(f);
    }
}

__attribute__((constructor(102))) static void switch_env(void)
{
    size_t i;
    static const char *const names[] = {
        SWITCH_BASE "/options.txt", SWITCH_BASE "/env.txt", SWITCH_BASE "/env",
    };
    int n;
    for (n = 0; n < 3; n++) {
        FILE *f = fopen(names[n], "r");
        char line[512];
        if (!f) continue;
        s_env_files++;
        opt_note(" [%s]%s", strrchr(names[n], '/') + 1, "");
        while (fgets(line, sizeof line, f)) {
            char *k = line, *eq, *v, *end;
            if (!memcmp(k, "\xEF\xBB\xBF", 3)) k += 3;   /* a UTF-8 mark */
            while (*k == ' ' || *k == '\t') k++;
            eq = strchr(k, '=');
            if (*k == '#' || !eq || eq == k) continue;
            /* trim both sides of the '=' and the line's end */
            for (end = eq; end > k && (end[-1] == ' ' || end[-1] == '\t'); end--) ;
            *end = 0;
            v = eq + 1;
            while (*v == ' ' || *v == '\t') v++;
            end = v + strcspn(v, "\r\n#");
            while (end > v && (end[-1] == ' ' || end[-1] == '\t')) end--;
            *end = 0;
            for (i = 0; i < sizeof k_opts / sizeof k_opts[0]; i++)
                if (!strcasecmp(k, k_opts[i].name)) break;
            if (i < sizeof k_opts / sizeof k_opts[0]) {
                if (k_opts[i].presence && !strcmp(v, "0")) unsetenv(k_opts[i].var);
                else setenv(k_opts[i].var, v, 1);
                opt_note(" %s=%s", k, v);
            } else if (!strncmp(k, "RECOMP_", 7) || !strncmp(k, "JSRF_", 5)) {
                setenv(k, v, 1);
                opt_note(" %s=%s", k, v);
            } else {
                opt_note(" %s=? (not an option)%s", k, "");
            }
        }
        fclose(f);
    }
    for (i = 0; i < sizeof k_env / sizeof k_env[0]; i++)
        setenv(k_env[i][0], k_env[i][1], 0);
#if defined(JSRF_DEKO3D)
    /* Widescreen/stretch merge migration: before the merge, a
     * JSRF_WIDE_STRETCH=1 line (the shipped options.txt had one)
     * asked for the filled-screen look on its own; that look is what
     * widescreen means now. A file that still carries the line and
     * does not ask for widescreen therefore reads as widescreen on,
     * so nobody is dropped back to a pillarbox by the upgrade. Only
     * when widescreen itself is absent: an explicit widescreen=0
     * beside stretch=1 is the menu's 4:3, and must stay 4:3. */
    {
        const char *s = getenv("JSRF_WIDE_STRETCH");
        const char *w = getenv("RECOMP_WIDESCREEN");
        if (s && atoi(s) != 0 && !(w && *w)) {
            setenv("RECOMP_WIDESCREEN", "1", 1);
            opt_note(" %s=%s", "widescreen(migrated)", "1");
        }
    }
#endif
}

/* The title-takeover check, and its explanation on the console
 * itself: if this message is all a player ever sees, it has to be
 * understandable there. */
extern int sw_mem_available(void);

static int launched_as_applet(void)
{
    /* The same test the guest memory makes (switch_mem.c): its five
     * process-memory syscalls hinted and a process handle passed, which
     * title takeover does and applet mode does not. */
    return !sw_mem_available();
}

/* One plain text screen, held until + is pressed. Only for problems
 * found before the renderer takes the window: the libnx console owns
 * the display here, and consoleUpdate is what puts each frame of it
 * on screen (without it the text is never presented). */
static void say_and_wait_for_plus(const char *message)
{
    PadState pad;
    consoleInit(NULL);
    fputs(message, stdout);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
        consoleUpdate(NULL);
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        svcSleepThread(20000000ULL);
    }
    consoleExit(NULL);
}

static void say_launch_mode_problem(void)
{
    say_and_wait_for_plus(
           "JSRF Encore\n\n"
           "This was started in applet mode (through the Album),\n"
           "which does not give the game enough memory or the\n"
           "system calls its memory design needs.\n\n"
           "Start it through title takeover instead:\n"
           "hold R while launching any installed game, and pick\n"
           "JSRF Encore from the homebrew menu that opens.\n\n"
           "Press + to exit.\n");
}

/* First launch with only a disc image in game/: check it the way the
 * other launchers do, unpack it into the folder with the in-tree
 * unpacker, and say the result in the log. A wrong-build image is not
 * unpacked: the engine would refuse it anyway, and the folder stays
 * clean for the right one. */
static int ends_with_iso(const char *name)
{
    size_t n = strlen(name);
    return n > 4 && !strcasecmp(name + n - 4, ".iso");
}

static int unpack_progress(void *ctx, uint64_t done, uint64_t total)
{
    static uint64_t last_mb;
    uint64_t mb = done >> 20;
    (void)ctx;
#if defined(JSRF_DEKO3D)
    nv2a_dk_set_progress(total ? (int)((done * 1000u) / total) : -1);
#endif
    if (mb - last_mb >= 256 || done == total) {
        last_mb = mb;
        fprintf(stderr, "[SWITCH] unpacking: %llu of %llu MB\n",
                (unsigned long long)(done >> 20),
                (unsigned long long)(total >> 20));
    }
    return 0;
}

/* What the game folder holds: -1 when default.xbe is there (the
 * extracted folder, the norm), otherwise how many disc images are,
 * with the last one seen in iso when a buffer is given. */
static int game_folder_images(const char *game, char *iso, size_t iso_n)
{
    char xbe[1100];
    struct stat st;
    DIR *d;
    struct dirent *e;
    int found = 0;
    snprintf(xbe, sizeof xbe, "%s/default.xbe", game);
    if (stat(xbe, &st) == 0) return -1;
    if (iso && iso_n) iso[0] = '\0';
    d = opendir(game);
    if (d) {
        while ((e = readdir(d)) != NULL) {
            if (ends_with_iso(e->d_name)) {
                if (iso && iso_n)
                    snprintf(iso, iso_n, "%s/%s", game, e->d_name);
                found++;
            }
        }
        closedir(d);
    }
    return found;
}

static void log_game_problem(int found, const char *game)
{
    if (found > 1)
        fprintf(stderr, "[SWITCH] %d disc images in %s; leave a "
                        "single image there, or unpack one "
                        "manually\n", found, game);
    else
        fprintf(stderr, "[SWITCH] no default.xbe and no disc image "
                        "in %s\n", game);
}

/* No game, or more than one disc image: said on screen, before the
 * debug server, the loading screen and every other thread starts.
 * Those have no shutdown path, so finding this out after them used
 * to end in the system error dialog instead of an explanation --
 * and a fresh install, whose game folder starts empty, is exactly
 * who meets it. Returns 1 when the screen was shown and the caller
 * should stop. A single image, right or wrong, still goes through
 * prepare_game_folder below as before. */
static int say_game_problem(const char *game)
{
    int found = game_folder_images(game, NULL, 0);
    char message[2048];
    if (found < 0 || found == 1) return 0;
    log_game_problem(found, game);
    if (found > 1)
        snprintf(message, sizeof message,
                 "JSRF Encore\n\n"
                 "%d disc images were found in:\n\n"
                 "  %s\n\n"
                 "Leave a single .iso there, or unpack one yourself\n"
                 "so that folder holds default.xbe and the Media\n"
                 "folder. Then start JSRF Encore again.\n\n"
                 "Press + to exit.\n", found, game);
    else
        snprintf(message, sizeof message,
                 "JSRF Encore\n\n"
                 "No game files were found.\n\n"
                 "The game does not come with this port. Copy your\n"
                 "own copy of the standalone US disc of Jet Set\n"
                 "Radio Future to:\n\n"
                 "  %s\n\n"
                 "Put either default.xbe and the Media folder there,\n"
                 "or a single .iso disc image, which the first\n"
                 "launch will unpack for you.\n\n"
                 "Then start JSRF Encore again.\n\n"
                 "Press + to exit.\n", game);
    say_and_wait_for_plus(message);
    return 1;
}

static void prepare_game_folder(const char *game)
{
    char iso[1100] = "";
    int found = game_folder_images(game, iso, sizeof iso);
    if (found < 0) return;   /* extracted folder: the norm */
    if (found != 1) {
        /* say_game_problem has already stopped the launch for this;
         * kept so this function still refuses on its own. */
        log_game_problem(found, game);
        return;
    }

    char why[640];
    int r = jsrf_xbe_check_iso(iso, why, sizeof why);
    if (r != JSRF_XBE_OK) {
        fprintf(stderr, "[SWITCH] %s\n", why);
        if (r == JSRF_XBE_OTHER)
            fprintf(stderr, "[SWITCH] %s\n", JSRF_XBE_OTHER_ADVICE);
        return;
    }
    fprintf(stderr, "[SWITCH] disc image OK; unpacking %s into %s\n",
            iso, game);
    char err[512] = "";
    if (xiso_extract(iso, game, unpack_progress, NULL, err, sizeof err) != 0) {
        fprintf(stderr, "[SWITCH] unpack failed: %s\n",
                err[0] ? err : "the image could not be unpacked");
        return;
    }
    r = jsrf_xbe_check_folder(game, why, sizeof why);
    if (r == JSRF_XBE_OK)
        fprintf(stderr, "[SWITCH] unpack complete; game folder ready\n");
    else
        fprintf(stderr, "[SWITCH] unpacked, but the folder check says: %s\n",
                why);
}

struct host_call { int (*host)(void); int rc; };

#if defined(JSRF_DEKO3D)
/* src/nv2a_dk/jsrf_debug_server.cpp: the debug server's boot and stop.
 * Boot reads JSRF_DKSERVER itself and does nothing when it is off, so
 * both calls are unconditional here. */
void jsrf_debug_server_boot(const char *base);
void jsrf_debug_server_stop(void);
#endif

/* ---- cores ----------------------------------------------------------
 *
 * libnx starts every pthread on the process's default core and lets it
 * run nowhere else: the engine's own thread, the GPU thread and every
 * guest thread queued on core 0 while cores 1 and 2 sat idle. Each
 * thread the engine starts comes through here first: it may run on any
 * core the process owns (the kernel moves a waiting thread to an idle
 * core it is allowed on), and its preferred core is dealt round the
 * others, so the busy threads start apart. */
static u32 app_core_mask(void)
{
    static u32 mask;
    u64 m = 0;
    if (!mask) {
        if (R_SUCCEEDED(svcGetInfo(&m, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)))
            mask = (u32)m & 0x7;   /* core 3 is the system's */
        if (!mask) mask = 1;
    }
    return mask;
}

/* The engine's threads, for the sampling profiler below. */
#define MAX_PROF_THREADS 32
static struct { Handle h; unsigned id; char what[8]; } s_threads[MAX_PROF_THREADS];
static volatile int s_nthreads;

void sw_thread_spread(const char *what, unsigned id);
void sw_thread_spread(const char *what, unsigned id)
{
    static volatile int next;
    u32 mask = app_core_mask();
    int cores[3], n = 0, c, ideal;
    Result rc;
    for (c = 0; c < 3; c++) if (mask & (1u << c)) cores[n++] = c;
    /* core 0 last: the main thread and the system's work live there */
    ideal = cores[(__atomic_fetch_add(&next, 1, __ATOMIC_RELAXED) + 1) % n];
    {
        int k = __atomic_fetch_add(&s_nthreads, 1, __ATOMIC_RELAXED);
        if (k < MAX_PROF_THREADS) {
            s_threads[k].id = id;
            snprintf(s_threads[k].what, sizeof s_threads[k].what, "%s", what);
            __atomic_store_n(&s_threads[k].h, threadGetCurHandle(), __ATOMIC_RELEASE);
        }
    }
    rc = svcSetThreadCoreMask(CUR_THREAD_HANDLE, ideal, mask);
    fprintf(stderr, "[SWITCH] thread %s %u: cores 0x%X, prefers %d%s\n",
            what, id, mask, ideal, R_SUCCEEDED(rc) ? "" : " (refused)");
}

/* One priority step above where it was made (a lower number on Horizon):
 * a thread that must run the moment it is woken, the NV2A flush ack. */
void sw_thread_raise(const char *what);
void sw_thread_raise(const char *what)
{
    s32 prio = 0;
    Result rc = svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    if (R_SUCCEEDED(rc)) rc = svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)(prio - 1));
    fprintf(stderr, "[SWITCH] thread %s: priority %d -> %d%s\n",
            what, (int)prio, (int)prio - 1, R_SUCCEEDED(rc) ? "" : " (refused)");
}

/* The same for a thread that wants one core in particular (the GL device's
 * own thread, nv2a_gfx_thread.c): `core` if this title may run there, else
 * the next in turn. RECOMP_GL_THREAD_CORE stands over the device's choice. */
void sw_thread_pin(const char *what, unsigned id, int core);
void sw_thread_pin(const char *what, unsigned id, int core)
{
    u32 mask = app_core_mask();
    const char *e = getenv("RECOMP_GL_THREAD_CORE");
    Result rc;
    if (e && *e >= '0' && *e <= '2') core = *e - '0';
    if (core < 0 || core > 2 || !(mask & (1u << core))) { sw_thread_spread(what, id); return; }
    {
        int k = __atomic_fetch_add(&s_nthreads, 1, __ATOMIC_RELAXED);
        if (k < MAX_PROF_THREADS) {
            s_threads[k].id = id;
            snprintf(s_threads[k].what, sizeof s_threads[k].what, "%s", what);
            __atomic_store_n(&s_threads[k].h, threadGetCurHandle(), __ATOMIC_RELEASE);
        }
    }
    rc = svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, 1u << core);
    fprintf(stderr, "[SWITCH] thread %s %u: core %d only%s\n",
            what, id, core, R_SUCCEEDED(rc) ? "" : " (refused)");
}

/* Every two seconds, how busy each core was, and now and then the clocks
 * (a profile's overclock applies to a title, and this says whether it
 * did). The kernel reports a core's idle time only to a thread running
 * on that core, so there is a small sampler pinned to each. */
static volatile u64 s_idle[3], s_tick[3];

static void core_sampler(void *arg)
{
    int core = (int)(intptr_t)arg;
    for (;;) {
        u64 idle = 0;
        svcGetInfo(&idle, InfoType_IdleTickCount, INVALID_HANDLE, UINT64_MAX);
        s_idle[core] = idle;
        s_tick[core] = armGetSystemTick();
        svcSleepThread(2000000000ull);
    }
}

/* ---- one-time clock check at startup (Shadow-nx clock watch, simplified) ----
 *
 * Shadow-nx watches the three clock rates once a second, re-applies a
 * wanted rate when the system or sys-clk moves it, and restores the
 * originals on exit. This is a fresh implementation of that mechanism,
 * written from the description in the verify report; no Shadow code
 * was copied (Shadow is GPL-3.0, JSRF is MIT).
 *
 * JSRF's half of it already existed: log_clocks() below reads the rates
 * every 30 s for the stock-clock gate in the flight harness. The full
 * watch / re-apply / restore loop landed as item 4 (commit d082905)
 * and flew as Boot 8 -- and the flight proved only the start re-apply
 * matters: it corrected a 307 MHz GPU lottery draw to 384 at start,
 * then the watcher fired not once more in ~8 min. So the loop is gone
 * (Nov 30, 2026 simplification): no watcher thread, no dock handling,
 * no restore on exit. What remains is a one-time check at startup, at
 * the same early point the old init ran.
 *
 * JSRF's wanted rate is stock (1020/384/1331 MHz, or lower values
 * from options.txt), so this check is a stock-enforcer, not a
 * boost-keeper. Default-off, on purpose: JSRF never set clocks
 * before, and a silent re-apply would fight sys-clk and could mask a
 * harness misconfiguration (a boosted launch title ID) by hiding it
 * instead of exposing it. clock_watch=1 in options.txt turns it on;
 * the readback logging stays always-on as before. */

static const struct { PcvModuleId id; const char *name; u32 stock_mhz; } k_clock_mods[] = {
    { PcvModuleId_CpuBus, "cpu", 1020 }, { PcvModuleId_GPU, "gpu", 384 }, { PcvModuleId_EMC, "mem", 1331 },
};
static u32 s_clock_want_mhz[3] = { 1020, 384, 1331 };

static int clocks_init_ok(void)
{
    static int ok = -1;
    if (ok < 0) ok = hosversionAtLeast(8, 0, 0) && R_SUCCEEDED(clkrstInitialize());
    return ok;
}

/* Reads all three rates in MHz; returns how many were read. */
static int clocks_read_mhz(u32 mhz[3])
{
    int i, n = 0;
    if (!clocks_init_ok()) return 0;
    for (i = 0; i < 3; i++) {
        ClkrstSession s;
        u32 hz = 0;
        mhz[i] = 0;
        if (R_SUCCEEDED(clkrstOpenSession(&s, k_clock_mods[i].id, 3))) {
            if (R_SUCCEEDED(clkrstGetClockRate(&s, &hz)))
                mhz[i] = hz / 1000000;
            clkrstCloseSession(&s);
        }
        if (mhz[i]) n++;
    }
    return n;
}

/* Applies the given rates in MHz; returns how many sets succeeded. */
static int clocks_apply_mhz(const u32 mhz[3])
{
    int i, n = 0;
    if (!clocks_init_ok()) return 0;
    for (i = 0; i < 3; i++) {
        ClkrstSession s;
        if (R_SUCCEEDED(clkrstOpenSession(&s, k_clock_mods[i].id, 3))) {
            if (R_SUCCEEDED(clkrstSetClockRate(&s, mhz[i] * 1000000u))) n++;
            clkrstCloseSession(&s);
        }
    }
    return n;
}

static void log_clocks(void)
{
    u32 mhz[3] = { 0, 0, 0 };
    if (clocks_read_mhz(mhz) == 0) {
        fprintf(stderr, "[SWPERF] clocks: not readable here\n");
        return;
    }
    fprintf(stderr, "[SWPERF] clocks: cpu %u MHz, gpu %u MHz, mem %u MHz\n",
            mhz[0], mhz[1], mhz[2]);
}

/* One-time startup check: read the rates once; if any domain differs
 * from the wanted rates, apply the wanted rates once and log the
 * pre-apply rates and how many sets succeeded. If all match, log a
 * clean pass. No thread, no polling, no dock handling, no restore. */
static void clock_check_once(void)
{
    static const char *const want_env[3] = { "JSRF_CLOCK_CPU", "JSRF_CLOCK_GPU", "JSRF_CLOCK_MEM" };
    const char *e;
    u32 cur[3] = { 0, 0, 0 };
    int i;
    e = getenv("JSRF_CLOCK_WATCH");
    if (!e || atoi(e) == 0) return;   /* default off: observe only */
    for (i = 0; i < 3; i++) {
        const char *w = getenv(want_env[i]);
        long v;
        if (!w) continue;
        v = atol(w);
        if (v < 1) v = 1;
        if (v > (long)k_clock_mods[i].stock_mhz) v = (long)k_clock_mods[i].stock_mhz;
        s_clock_want_mhz[i] = (u32)v;
    }
    if (clocks_read_mhz(cur) != 3) {
        fprintf(stderr, "[SWITCH] clocks: one-time check on but rates not readable, staying observe-only\n");
        return;
    }
    fprintf(stderr, "[SWITCH] clocks: one-time check on, wanted cpu %u MHz, gpu %u MHz, mem %u MHz; "
            "read cpu %u MHz, gpu %u MHz, mem %u MHz\n",
            s_clock_want_mhz[0], s_clock_want_mhz[1], s_clock_want_mhz[2],
            cur[0], cur[1], cur[2]);
    if (cur[0] != s_clock_want_mhz[0] || cur[1] != s_clock_want_mhz[1] || cur[2] != s_clock_want_mhz[2]) {
        int applied = clocks_apply_mhz(s_clock_want_mhz);
        fprintf(stderr, "[SWITCH] clocks: corrected at start (%d/3 applied; was cpu %u MHz, gpu %u MHz, mem %u MHz)\n",
                applied, cur[0], cur[1], cur[2]);
    } else {
        fprintf(stderr, "[SWITCH] clocks: already at wanted rates, nothing to correct\n");
    }
}

/* ---- clock floor: raise-only to stock, handheld only, default on ----
 *
 * Why: a boot can draw GPU 307 MHz instead of 384 (the "lottery",
 * roughly one boot in three on the test console). A run on that draw
 * fails the stock-clock gate and has to be thrown away and rebooted,
 * which costs flights a lot of time. clock_check_once() above
 * fixed it at start, but it is off by default, so players and every
 * flight without clock_watch=1 still drew the short straw.
 *
 * What: at boot and then every 2 s (the perf reporter's round), read
 * the three rates; in handheld mode, any domain that reads BELOW its
 * floor is set back to the floor. The floor is stock (1020 / 384 /
 * 1331.2 MHz), or a lower clock_cpu/gpu/mem override when clock_watch
 * is on, so a deliberate under-clock test is not undone. It never
 * lowers a rate and never sets above the floor, so a boosted title or
 * a sys-clk overclock is left alone and still shows in the [SWPERF]
 * clocks line: the two reasons the old check stayed off by default (it
 * could fight sys-clk, and it could hide a boosted launch title by
 * pulling it back to stock) do not apply to a raise-only floor.
 * Docked it does nothing (docked rates are above these floors anyway,
 * and the dock is the system's call). Every correction is logged.
 *
 * Tug-of-war guard: if something keeps pulling a rate back down
 * (sys-clk set below stock, say), a 4th apply event inside 60 s stands
 * the floor down for the rest of the boot, logged, rather than fight.
 *
 * The rule is the one the SPM port ships and has run on hardware
 * (raise-only to stock, handheld only, stand down on a tug-of-war),
 * written here around JSRF's own clock helpers.
 * clock_floor=0 in options.txt turns it off.
 *
 * clock_floor_decide() is kept free of libnx calls so the host test
 * (tests/clock_floor) can compile it verbatim. */
typedef struct {
    u64 apply_tick[3];   /* ticks of the last three apply events, oldest first */
    int applies;         /* apply events this boot */
    int stood_down;      /* the tug-of-war guard fired: inactive for the boot */
} ClockFloor;

/* Returns a mask of the domains (bit i = k_clock_mods[i]) to raise to
 * floor_hz[i] now, 0 for nothing to do, or -1 when this call stood the
 * floor down. A domain that read 0 (unreadable) is never touched. */
static int clock_floor_decide(ClockFloor *f, const u32 hz[3], const u32 floor_hz[3],
                              u64 now, u64 window)
{
    int i, mask = 0;
    if (f->stood_down) return 0;
    for (i = 0; i < 3; i++)
        if (hz[i] != 0 && hz[i] < floor_hz[i]) mask |= 1 << i;
    if (!mask) return 0;
    if (f->applies >= 3 && now - f->apply_tick[0] < window
        && now - f->apply_tick[1] < window && now - f->apply_tick[2] < window) {
        f->stood_down = 1;
        return -1;
    }
    f->applies++;
    f->apply_tick[0] = f->apply_tick[1];
    f->apply_tick[1] = f->apply_tick[2];
    f->apply_tick[2] = now;
    return mask;
}
/* ---- end clock_floor_decide ---- */

/* ---- save_backup ---- */
/* Boot-time save backups (see SAVE-BACKUPS-DESIGN-2026-12-18.md).
 *
 * At every boot, before the engine starts, the save-bearing files are
 * copied byte-exact into <base>/save-backups/boot-<UTC stamp>/:
 * options.txt and settings from the title folder, game/UDATA (the
 * game's saved games, which the path layer maps into the game
 * folder), and save/TitleData + save/UserData (the T: and U: drives).
 * Cache, SystemData and the partition images are scratch the path
 * layer recreates, so they are not copied. The newest five backups
 * are kept; a boot whose set is unchanged makes no new copy. Any
 * failure is reported and otherwise ignored: this code must never
 * stop a boot or touch anything outside save-backups/.
 *
 * Kept free of libnx calls (the clock_floor_decide pattern) so the
 * host test in tests/save_backup can compile it verbatim. */

#define SB_PATH_MAX  768
#define SB_MAX_FILES 4096
#define SB_DEPTH_MAX 16

typedef struct {
    char rel[SB_PATH_MAX];      /* path relative to the title folder */
    unsigned long long size;
    uint64_t hash;              /* FNV-1a 64 of the file's bytes */
} SbFile;

typedef struct {
    SbFile files[SB_MAX_FILES];
    int count;
    int errors;                 /* sources that could not be read */
    int truncated;              /* a walk cap was hit: set is partial */
    unsigned long long bytes;
    uint64_t digest;            /* FNV-1a 64 over the manifest lines */
} SbSet;

static uint64_t sb_fnv(const void *data, size_t len, uint64_t h)
{
    const unsigned char *p = (const unsigned char *)data;
    size_t i;
    for (i = 0; i < len; i++) { h ^= (uint64_t)p[i]; h *= 1099511628211ULL; }
    return h;
}

static int sb_hash_file(const char *path, uint64_t *hash_out,
                        unsigned long long *size_out)
{
    FILE *f = fopen(path, "rb");
    unsigned char buf[8192];
    size_t n;
    uint64_t h = 1469598103934665603ULL;
    unsigned long long total = 0;
    if (!f) return -1;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        h = sb_fnv(buf, n, h);
        total += (unsigned long long)n;
    }
    if (ferror(f)) { fclose(f); return -1; }
    fclose(f);
    *hash_out = h;
    *size_out = total;
    return 0;
}

static char *sb_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static void sb_mkdir_p(const char *path)
{
    char tmp[SB_PATH_MAX];
    size_t len = strlen(path);
    char *p;
    if (len == 0 || len >= sizeof tmp) return;
    memcpy(tmp, path, len + 1);
    for (p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = '\0'; mkdir(tmp, 0755); *p = '/'; }
    }
    mkdir(tmp, 0755);
}

static void sb_mkdir_parent(const char *path)
{
    char tmp[SB_PATH_MAX];
    size_t len = strlen(path);
    char *slash;
    if (len == 0 || len >= sizeof tmp) return;
    memcpy(tmp, path, len + 1);
    slash = strrchr(tmp, '/');
    if (slash && slash != tmp) { *slash = '\0'; sb_mkdir_p(tmp); }
}

static int sb_cmp_names(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int sb_cmp_files(const void *a, const void *b)
{
    return strcmp(((const SbFile *)a)->rel, ((const SbFile *)b)->rel);
}

static int sb_cmp_rows(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

static void sb_add_entry(SbSet *set, const char *base, const char *rel)
{
    char path[SB_PATH_MAX];
    SbFile *e;
    snprintf(path, sizeof path, "%s/%s", base, rel);
    if (set->count >= SB_MAX_FILES) { set->truncated = 1; return; }
    e = &set->files[set->count];
    if (sb_hash_file(path, &e->hash, &e->size) != 0) { set->errors++; return; }
    snprintf(e->rel, sizeof e->rel, "%s", rel);
    set->bytes += e->size;
    set->count++;
}

static void sb_walk(SbSet *set, const char *base, const char *rel, int depth)
{
    char path[SB_PATH_MAX];
    DIR *d;
    struct dirent *de;
    char **names = NULL;
    size_t count = 0, cap = 0, i;
    snprintf(path, sizeof path, "%s/%s", base, rel);
    d = opendir(path);
    if (!d) return;                     /* absent tree: nothing to copy */
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (count == cap) {
            char **nn = (char **)realloc(names, (cap = cap ? cap * 2 : 32) * sizeof *names);
            if (!nn) { set->errors++; break; }
            names = nn;
        }
        if (!(names[count] = sb_strdup(de->d_name))) { set->errors++; break; }
        count++;
    }
    closedir(d);
    if (count > 1) qsort(names, count, sizeof *names, sb_cmp_names);
    for (i = 0; i < count; i++) {
        char child[SB_PATH_MAX], full[SB_PATH_MAX];
        struct stat st;
        snprintf(child, sizeof child, "%s/%s", rel, names[i]);
        snprintf(full, sizeof full, "%s/%s", base, child);
        if (stat(full, &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                if (depth < SB_DEPTH_MAX) sb_walk(set, base, child, depth + 1);
                else set->truncated = 1;
            } else if (S_ISREG(st.st_mode)) {
                sb_add_entry(set, base, child);
            }
        }
        free(names[i]);
    }
    free(names);
}

static void sb_collect(SbSet *set, const char *base)
{
    char path[SB_PATH_MAX];
    struct stat st;
    set->count = 0;
    set->errors = 0;
    set->truncated = 0;
    set->bytes = 0;
    snprintf(path, sizeof path, "%s/options.txt", base);
    if (stat(path, &st) == 0 && S_ISREG(st.st_mode))
        sb_add_entry(set, base, "options.txt");
    snprintf(path, sizeof path, "%s/settings", base);
    if (stat(path, &st) == 0 && S_ISREG(st.st_mode))
        sb_add_entry(set, base, "settings");
    sb_walk(set, base, "game/UDATA", 0);
    sb_walk(set, base, "save/TitleData", 0);
    sb_walk(set, base, "save/UserData", 0);
    if (set->count > 1)
        qsort(set->files, (size_t)set->count, sizeof(SbFile), sb_cmp_files);
    {
        uint64_t h = 1469598103934665603ULL;
        int i;
        for (i = 0; i < set->count; i++) {
            char line[SB_PATH_MAX + 64];
            int n = snprintf(line, sizeof line, "%s %llu %016llx\n",
                             set->files[i].rel, set->files[i].size,
                             (unsigned long long)set->files[i].hash);
            if (n > 0) h = sb_fnv(line, (size_t)n, h);
        }
        set->digest = h;
    }
}

static int sb_copy_file(const char *src, const char *dst)
{
    FILE *in = fopen(src, "rb");
    FILE *out;
    unsigned char buf[8192];
    size_t n;
    int bad = 0;
    if (!in) return -1;
    out = fopen(dst, "wb");
    if (!out) { fclose(in); return -1; }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { bad = 1; break; }
    }
    if (ferror(in)) bad = 1;
    fclose(in);
    if (fclose(out) != 0) bad = 1;
    return bad ? -1 : 0;
}

/* Removes a file or a folder tree. Only ever called on paths inside
 * save-backups/ that this code constructed: the partial folder of a
 * failed run, and rotated-out boot-* folders. */
static void sb_remove_tree(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                char child[SB_PATH_MAX];
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                snprintf(child, sizeof child, "%s/%s", path, de->d_name);
                sb_remove_tree(child);
            }
            closedir(d);
        }
        rmdir(path);
    } else {
        remove(path);
    }
}

/* Lists the boot-* folder names in root, oldest first (the UTC stamp
 * sorts chronologically). Returns the count, capped at max. */
static int sb_list_backups(const char *root, char (*names)[64], int max)
{
    DIR *d = opendir(root);
    struct dirent *de;
    int count = 0;
    if (!d) return 0;
    while ((de = readdir(d)) != NULL) {
        char full[SB_PATH_MAX];
        struct stat st;
        if (strncmp(de->d_name, "boot-", 5)) continue;
        snprintf(full, sizeof full, "%s/%s", root, de->d_name);
        if (stat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        if (count < max) {
            snprintf(names[count], 64, "%s", de->d_name);
            count++;
        }
    }
    closedir(d);
    if (count > 1) qsort(names, (size_t)count, 64, sb_cmp_rows);
    return count;
}

static int sb_read_digest(const char *backup_dir, uint64_t *digest_out)
{
    char path[SB_PATH_MAX];
    char line[128];
    FILE *f;
    snprintf(path, sizeof path, "%s/manifest.txt", backup_dir);
    f = fopen(path, "r");
    if (!f) return -1;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "digest ", 7)) {
            *digest_out = (uint64_t)strtoull(line + 7, NULL, 16);
            fclose(f);
            return 0;
        }
    }
    fclose(f);
    return -1;
}

static const char sb_howto[] =
    "JSRF Encore keeps the newest few boot-time backups of your saves\n"
    "in this folder, one per boot that changed anything, named by the\n"
    "UTC time of the boot. A backup holds options.txt, settings, the\n"
    "game saves under game/UDATA, and the T:/U: data under save/.\n"
    "\n"
    "To restore one: quit the game first. Copy the backup's\n"
    "options.txt and settings back into the jsrf-encore folder, its\n"
    "game/UDATA folder back into game/, and its save/TitleData and\n"
    "save/UserData folders back into save/, replacing what is there.\n"
    "Then launch the game as usual.\n";

/* Backs up the save-bearing set under base. stamp is the caller's
 * UTC stamp (YYYYMMDD-HHMMSS). keep is how many backups to retain.
 * Returns 1 when a new backup was made, 0 when there was nothing to
 * do (no save files yet, or the set is unchanged since the newest
 * backup), -1 on failure. report always says what happened; the
 * caller logs it and never branches on the result. */
static int save_backup_run(const char *base, const char *stamp, int keep,
                           char *report, size_t report_sz)
{
    static SbSet set;
    char root[SB_PATH_MAX];
    char name[64];
    char dest[SB_PATH_MAX];
    int i, nbackups;
    char backups[64][64];

    sb_collect(&set, base);
    if (set.count == 0) {
        snprintf(report, report_sz, "no save files yet, nothing to back up");
        return 0;
    }
    snprintf(root, sizeof root, "%s/save-backups", base);
    nbackups = sb_list_backups(root, backups, 64);
    if (nbackups > 0) {
        char newest[SB_PATH_MAX];
        uint64_t prev = 0;
        snprintf(newest, sizeof newest, "%s/%s", root, backups[nbackups - 1]);
        if (sb_read_digest(newest, &prev) == 0 && prev == set.digest) {
            snprintf(report, report_sz,
                     "skipped (unchanged since %s)", backups[nbackups - 1]);
            return 0;
        }
    }
    sb_mkdir_p(root);
    {
        char howto[SB_PATH_MAX];
        struct stat st;
        snprintf(howto, sizeof howto, "%s/HOW-TO-RESTORE.txt", root);
        if (stat(howto, &st) != 0) {
            FILE *f = fopen(howto, "w");
            if (f) { fputs(sb_howto, f); fclose(f); }
        }
    }
    snprintf(name, sizeof name, "boot-%s", stamp);
    for (i = 2; ; i++) {
        struct stat st;
        snprintf(dest, sizeof dest, "%s/%s", root, name);
        if (stat(dest, &st) != 0) break;
        snprintf(name, sizeof name, "boot-%s-%d", stamp, i);
    }
    sb_mkdir_p(dest);
    for (i = 0; i < set.count; i++) {
        char src[SB_PATH_MAX], dst[SB_PATH_MAX];
        snprintf(src, sizeof src, "%s/%s", base, set.files[i].rel);
        snprintf(dst, sizeof dst, "%s/%s", dest, set.files[i].rel);
        sb_mkdir_parent(dst);
        if (sb_copy_file(src, dst) != 0) {
            sb_remove_tree(dest);
            snprintf(report, report_sz, "FAILED (could not copy %s), continuing without one",
                     set.files[i].rel);
            return -1;
        }
    }
    {
        char mpath[SB_PATH_MAX];
        FILE *f;
        snprintf(mpath, sizeof mpath, "%s/manifest.txt", dest);
        f = fopen(mpath, "w");
        if (!f) {
            sb_remove_tree(dest);
            snprintf(report, report_sz, "FAILED (could not write the backup manifest), continuing without one");
            return -1;
        }
        fprintf(f, "digest %016llx\n", (unsigned long long)set.digest);
        for (i = 0; i < set.count; i++)
            fprintf(f, "%s %llu %016llx\n", set.files[i].rel, set.files[i].size,
                    (unsigned long long)set.files[i].hash);
        if (fclose(f) != 0) {
            sb_remove_tree(dest);
            snprintf(report, report_sz, "FAILED (could not finish the backup manifest), continuing without one");
            return -1;
        }
    }
    for (i = 0; i < set.count; i++) {
        char dst[SB_PATH_MAX];
        uint64_t h;
        unsigned long long sz;
        snprintf(dst, sizeof dst, "%s/%s", dest, set.files[i].rel);
        if (sb_hash_file(dst, &h, &sz) != 0 || h != set.files[i].hash
                || sz != set.files[i].size) {
            sb_remove_tree(dest);
            snprintf(report, report_sz, "FAILED (the copy of %s did not verify), continuing without one",
                     set.files[i].rel);
            return -1;
        }
    }
    if (set.errors == 0 && !set.truncated && keep > 0) {
        nbackups = sb_list_backups(root, backups, 64);
        while (nbackups > keep) {
            char old[SB_PATH_MAX];
            snprintf(old, sizeof old, "%s/%s", root, backups[0]);
            sb_remove_tree(old);
            nbackups = sb_list_backups(root, backups, 64);
        }
    }
    snprintf(report, report_sz, "%d file(s), %llu B -> save-backups/%s%s",
             set.count, set.bytes, name,
             (set.errors || set.truncated) ? " (partial set: some sources unreadable)" : "");
    return 1;
}
/* ---- end save_backup ---- */

static ClockFloor s_floor;
static int s_floor_on = -1;   /* -1: options not read yet */
static u32 s_floor_hz[3] = { 1020000000u, 384000000u, 1331200000u };

/* Rates in Hz, not truncated MHz: stock EMC is 1331.2 MHz, and a floor
 * of 1331.0 would never match a read. Returns how many were read. */
static int clocks_read_hz(u32 hz[3])
{
    int i, n = 0;
    if (!clocks_init_ok()) return 0;
    for (i = 0; i < 3; i++) {
        ClkrstSession s;
        hz[i] = 0;
        if (R_SUCCEEDED(clkrstOpenSession(&s, k_clock_mods[i].id, 3))) {
            if (R_FAILED(clkrstGetClockRate(&s, &hz[i]))) hz[i] = 0;
            clkrstCloseSession(&s);
        }
        if (hz[i]) n++;
    }
    return n;
}

static void clock_floor_step(void)
{
    u32 hz[3];
    int mask, i;
    if (s_floor_on < 0) {
        const char *e = getenv("JSRF_CLOCK_FLOOR");
        const char *w = getenv("JSRF_CLOCK_WATCH");
        s_floor_on = !(e && atoi(e) == 0);
        /* clock_watch's overrides are already capped at stock; a lower
         * one becomes that domain's floor. */
        if (w && atoi(w) != 0)
            for (i = 0; i < 3; i++)
                if (s_clock_want_mhz[i] < k_clock_mods[i].stock_mhz)
                    s_floor_hz[i] = s_clock_want_mhz[i] * 1000000u;
        if (!s_floor_on)
            fprintf(stderr, "[SWITCH] clockfloor: off (clock_floor=0)\n");
        else if (!clocks_init_ok())
            fprintf(stderr, "[SWITCH] clockfloor: rates not readable, floor inactive\n");
        else
            fprintf(stderr, "[SWITCH] clockfloor: on, handheld floor cpu %u, gpu %u, mem %u MHz\n",
                    s_floor_hz[0] / 1000000u, s_floor_hz[1] / 1000000u, s_floor_hz[2] / 1000000u);
    }
    if (!s_floor_on || s_floor.stood_down || !clocks_init_ok()) return;
    if (appletGetOperationMode() != AppletOperationMode_Handheld) return;
    if (clocks_read_hz(hz) == 0) return;
    mask = clock_floor_decide(&s_floor, hz, s_floor_hz, armGetSystemTick(),
                              armGetSystemTickFreq() * 60);
    if (mask < 0) {
        fprintf(stderr, "[SWITCH] clockfloor: tug-of-war, %d applies in 60 s, standing down for this boot\n",
                s_floor.applies + 1);
        return;
    }
    for (i = 0; i < 3; i++) {
        ClkrstSession s;
        int ok = 0;
        if (!(mask & (1 << i))) continue;
        if (R_SUCCEEDED(clkrstOpenSession(&s, k_clock_mods[i].id, 3))) {
            ok = R_SUCCEEDED(clkrstSetClockRate(&s, s_floor_hz[i]));
            clkrstCloseSession(&s);
        }
        fprintf(stderr, "[SWITCH] clockfloor: %s %u -> %u MHz%s (apply #%d)\n",
                k_clock_mods[i].name, hz[i] / 1000000u, s_floor_hz[i] / 1000000u,
                ok ? "" : " refused", s_floor.applies);
    }
}

/* [VBLJIT] accumulator reader (kernel_bridge.c; declared in
 * nv2a_backend.h, which this TU does not include). */
extern int kernel_vblank_jitter(double *, double *, double *);

static void perf_reporter(void *arg)
{
    u64 pi[3] = { 0 }, pt[3] = { 0 };
    u32 mask = app_core_mask();
    int round = 0, c;
    static u64 last_alive;      /* tick of the last [SWITCH] alive line */
    (void)arg;
    for (;; round++) {
        char line[160];
        int n = snprintf(line, sizeof line, "[SWPERF] cores busy:");
        svcSleepThread(2000000000ull);
        for (c = 0; c < 3; c++) {
            u64 i = s_idle[c], t = s_tick[c];
            if (!(mask & (1u << c))) continue;
            if (pt[c] && t > pt[c])
                n += snprintf(line + n, sizeof line - n, " %d:%3d%%", c,
                              (int)(100 - (i - pi[c]) * 100 / (t - pt[c])));
            pi[c] = i; pt[c] = t;
        }
        if (round) fprintf(stderr, "%s\n", line);
        /* Named heartbeat: one [SWITCH] alive line every 5 s, so a log
         * that stops with these still coming reads as a hang. The loop
         * wakes every 2 s; the tick check, not the round count, sets
         * the 5 s spacing. */
        {
            u64 now = armGetSystemTick();
            if (!last_alive)
                last_alive = now;
            else if (now - last_alive >= armGetSystemTickFreq() * 5) {
                last_alive = now;
                fprintf(stderr, "[SWITCH] alive\n");
            }
        }
#if defined(JSRF_DEKO3D)
        if (round) {
            /* 4096, as in skeammer's caller: his full [perf] report is
             * several lines and does not fit in less. */
            static char renderer[4096];
            nv2a_dk_perf(renderer, sizeof renderer, 2.0);
            fprintf(stderr, "%s\n", renderer);
        }
#endif
        if (round) {
            /* [VBLJIT] vblank-grid delivery jitter (RECOMP_VBLANK_NS):
             * one line per [perf] block; gate off the accessor
             * returns 0 and nothing prints. */
            double vjm, vjp50, vjp90;
            int vjn = kernel_vblank_jitter(&vjm, &vjp50, &vjp90);
            if (vjn > 0)
                fprintf(stderr, "[VBLJIT] n=%d mean=%.0f p50=%.0f p90=%.0f\n",
                        vjn, vjm, vjp50, vjp90);
        }
        clock_floor_step();
        if (round % 15 == 0) log_clocks();
    }
}

/* ---- sampling profiler (JSRF_SAMPLE=1 in <base>/env) ------------------
 *
 * Every two milliseconds each engine thread is paused for an instant and
 * its program counter read (svcSetThreadActivity, svcGetThreadContext3:
 * the kernel hands a process its own paused threads' registers). Every
 * ten seconds the busiest addresses per thread go to the log as offsets
 * into the .nro; tools/switch/prof.sh turns them into function names
 * with addr2line, on the machine that has the .elf. A thread asleep in
 * the kernel is counted at the svc it sleeps in, so waiting shows up as
 * waiting rather than vanishing. */
#define PROF_SLOTS 8192
typedef struct { u64 pc; u32 n; } ProfSlot;
static ProfSlot s_prof[MAX_PROF_THREADS][PROF_SLOTS];
static u32 s_prof_total[MAX_PROF_THREADS], s_prof_lost[MAX_PROF_THREADS];

/* The same samples again, keyed on the call chain: pc, lr and two saved
 * returns up the frame-pointer chain. A thread waiting in an svc shows
 * up above only as the svc; this says whose wait it is. */
#define PROF_DEPTH 6
#define STACK_SLOTS 2048
typedef struct { u64 a[PROF_DEPTH]; u32 n; } StackSlot;
static StackSlot s_stk[MAX_PROF_THREADS][STACK_SLOTS];

static void stack_add(int t, const u64 *a)
{
    u64 h = a[0] ^ (a[1] * 31) ^ (a[2] * 131) ^ (a[3] * 1031);
    u32 i = (u32)((h >> 2) * 2654435761u) & (STACK_SLOTS - 1), k;
    for (k = 0; k < 32; k++, i = (i + 1) & (STACK_SLOTS - 1)) {
        StackSlot *sl = &s_stk[t][i];
        if (!sl->n) { memcpy(sl->a, a, sizeof sl->a); sl->n = 1; return; }
        if (!memcmp(sl->a, a, sizeof sl->a)) { sl->n++; return; }
    }
}

static void stack_of(const ThreadContext *ctx, u64 *a)
{
    u64 fp = ctx->fp;
    int d;
    a[0] = ctx->pc.x;
    a[1] = ctx->lr;
    for (d = 2; d < PROF_DEPTH; d++) {
        const u64 *f;
        a[d] = 0;
        if (!crash_readable(fp)) continue;
        f = (const u64 *)(uintptr_t)fp;
        a[d] = f[1];
        if (f[0] <= fp) { fp = 0; continue; }
        fp = f[0];
    }
}

static void stack_dump(int t, u64 base, u32 total)
{
    enum { TOP = 12 };
    StackSlot top[TOP];
    int n = 0, i, j, d;
    for (i = 0; i < STACK_SLOTS; i++) {
        StackSlot sl = s_stk[t][i];
        if (!sl.n) continue;
        if (n < TOP) top[n++] = sl;
        else if (sl.n > top[TOP - 1].n) top[TOP - 1] = sl;
        else continue;
        for (j = n - 1; j > 0 && top[j].n > top[j - 1].n; j--) {
            StackSlot x = top[j]; top[j] = top[j - 1]; top[j - 1] = x;
        }
    }
    for (i = 0; i < n; i++) {
        char line[256];
        int k = snprintf(line, sizeof line, "[SWPROF]   %5.1f%%  stack",
                         100.0 * top[i].n / total);
        for (d = 0; d < PROF_DEPTH && top[i].a[d]; d++) {
            u64 a = top[i].a[d];
            if (a >= base && a < base + 0x10000000ull)
                k += snprintf(line + k, sizeof line - k, "%s nro+0x%llx", d ? " <" : "",
                              (unsigned long long)(a - base));
            else
                k += snprintf(line + k, sizeof line - k, "%s ?", d ? " <" : "");
        }
        fprintf(stderr, "%s\n", line);
    }
    memset(s_stk[t], 0, sizeof s_stk[t]);
}

/* The whole run's samples too, never reset, so the profile can be summed
 * by function rather than read ten seconds and two dozen addresses at a
 * time: the recompiled game's time is spread over thousands of addresses,
 * and the top two dozen of each report showed a quarter of it. Written
 * every minute to Logs/prof-pcs.txt (offset and count per line, per
 * thread); prof.sh reads it from beside the log and names the functions. */
#define RUN_THREADS 16
#define RUN_SLOTS 32768
static ProfSlot *s_run[RUN_THREADS];
static u32 s_run_total[RUN_THREADS], s_run_lost[RUN_THREADS];

/* The game thread's samples once more, by area (the stage file last
 * loaded, recomp_manual.c): what it does in a crowd (99th Street) beside
 * what it does where there is none (the garage) names the work that grows
 * with the people on screen. In prof-pcs.txt as threads "engine 0@StgNN". */
#define STAGE_TABS 64
static ProfSlot *s_stage_run[STAGE_TABS];
static u32 s_stage_total[STAGE_TABS], s_stage_lost[STAGE_TABS];
extern int xbox_current_stage(void);

static int slot_add(ProfSlot *tab, u64 pc)
{
    u32 i = (u32)((pc >> 2) * 2654435761u) & (RUN_SLOTS - 1), k;
    for (k = 0; k < 64; k++, i = (i + 1) & (RUN_SLOTS - 1)) {
        if (tab[i].pc == pc) { tab[i].n++; return 1; }
        if (!tab[i].pc) { tab[i].pc = pc; tab[i].n = 1; return 1; }
    }
    return 0;
}

static void run_add(int t, u64 pc)
{
    ProfSlot *tab;
    if (t >= RUN_THREADS) return;
    if (!(tab = s_run[t]) && !(tab = s_run[t] = calloc(RUN_SLOTS, sizeof *tab))) return;
    s_run_total[t]++;
    if (!slot_add(tab, pc)) s_run_lost[t]++;
    if (!strcmp(s_threads[t].what, "engine")) {
        int st = xbox_current_stage();
        if (st >= 0 && st < STAGE_TABS
         && (s_stage_run[st] || (s_stage_run[st] = calloc(RUN_SLOTS, sizeof(ProfSlot))))) {
            s_stage_total[st]++;
            if (!slot_add(s_stage_run[st], pc)) s_stage_lost[st]++;
        }
    }
}

static void run_dump(u64 base)
{
    char path[1100], tmp[1110];
    FILE *f;
    int t, nt = s_nthreads < RUN_THREADS ? s_nthreads : RUN_THREADS;
    if (!s_logs_dir[0]) return;
    snprintf(path, sizeof path, "%s/prof-pcs.txt", s_logs_dir);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if (!(f = fopen(tmp, "w"))) return;
    setvbuf(f, NULL, _IOFBF, 64 * 1024);
    fprintf(f, "# JSRF Switch whole-run samples: thread lines, then offset count\n");
    for (t = 0; t < nt; t++) {
        const ProfSlot *tab = s_run[t];
        u32 i, outside = 0;
        if (!tab || s_run_total[t] < 50) continue;
        fprintf(f, "T %s %u %u %u\n", s_threads[t].what, s_threads[t].id,
                s_run_total[t], s_run_lost[t]);
        for (i = 0; i < RUN_SLOTS; i++) {
            if (!tab[i].n) continue;
            if (tab[i].pc >= base && tab[i].pc < base + 0x10000000ull)
                fprintf(f, "%llx %u\n", (unsigned long long)(tab[i].pc - base), tab[i].n);
            else
                outside += tab[i].n;
        }
        if (outside) fprintf(f, "outside %u\n", outside);
    }
    for (t = 0; t < STAGE_TABS; t++) {
        const ProfSlot *tab = s_stage_run[t];
        u32 i, outside = 0;
        if (!tab || s_stage_total[t] < 50) continue;
        fprintf(f, "T engine 0@Stg%02d %u %u\n", t, s_stage_total[t], s_stage_lost[t]);
        for (i = 0; i < RUN_SLOTS; i++) {
            if (!tab[i].n) continue;
            if (tab[i].pc >= base && tab[i].pc < base + 0x10000000ull)
                fprintf(f, "%llx %u\n", (unsigned long long)(tab[i].pc - base), tab[i].n);
            else
                outside += tab[i].n;
        }
        if (outside) fprintf(f, "outside %u\n", outside);
    }
    fclose(f);
    remove(path);
    rename(tmp, path);
}

static void prof_add(int t, u64 pc)
{
    run_add(t, pc);
    u32 i = (u32)((pc >> 2) * 2654435761u) & (PROF_SLOTS - 1), k;
    for (k = 0; k < 32; k++, i = (i + 1) & (PROF_SLOTS - 1)) {
        if (s_prof[t][i].pc == pc) { s_prof[t][i].n++; return; }
        if (!s_prof[t][i].pc) { s_prof[t][i].pc = pc; s_prof[t][i].n = 1; return; }
    }
    s_prof_lost[t]++;
}

static void prof_dump(u64 base)
{
    int t, nt = s_nthreads < MAX_PROF_THREADS ? s_nthreads : MAX_PROF_THREADS;
    for (t = 0; t < nt; t++) {
        enum { TOP = 24 };
        ProfSlot top[TOP];
        int nt2 = 0, i, j;
        u32 total = s_prof_total[t];
        if (total < 50) continue;
        for (i = 0; i < PROF_SLOTS; i++) {
            ProfSlot sl = s_prof[t][i];
            if (!sl.n) continue;
            if (nt2 < TOP) top[nt2++] = sl;
            else if (sl.n > top[TOP - 1].n) top[TOP - 1] = sl;
            else continue;
            for (j = nt2 - 1; j > 0 && top[j].n > top[j - 1].n; j--) {
                ProfSlot x = top[j]; top[j] = top[j - 1]; top[j - 1] = x;
            }
        }
        { extern int xbox_current_stage(void);
          extern const char *xbox_stage_name(int);
          int stage = xbox_current_stage();
          if (stage >= 0)
              fprintf(stderr, "[SWPROF] thread %s %u: %u samples, in Stg%02d %s\n",
                      s_threads[t].what, s_threads[t].id, total, stage, xbox_stage_name(stage));
          else
              fprintf(stderr, "[SWPROF] thread %s %u: %u samples\n",
                      s_threads[t].what, s_threads[t].id, total); }
        for (i = 0; i < nt2; i++) {
            u64 pc = top[i].pc;
            if (pc >= base && pc < base + 0x10000000ull)
                fprintf(stderr, "[SWPROF]   %5.1f%%  nro+0x%llx\n",
                        100.0 * top[i].n / total, (unsigned long long)(pc - base));
            else
                fprintf(stderr, "[SWPROF]   %5.1f%%  0x%llx (outside the .nro)\n",
                        100.0 * top[i].n / total, (unsigned long long)pc);
        }
        stack_dump(t, base, total);
        memset(s_prof[t], 0, sizeof s_prof[t]);
        s_prof_total[t] = s_prof_lost[t] = 0;
    }
}

static void prof_sampler(void *arg)
{
    u64 base = module_base(), last = armGetSystemTick();
    (void)arg;
    for (;;) {
        int t, nt = s_nthreads < MAX_PROF_THREADS ? s_nthreads : MAX_PROF_THREADS;
        svcSleepThread(2000000ull);
        for (t = 0; t < nt; t++) {
            Handle h = __atomic_load_n(&s_threads[t].h, __ATOMIC_ACQUIRE);
            ThreadContext ctx;
            if (!h || R_FAILED(svcSetThreadActivity(h, ThreadActivity_Paused))) continue;
            if (R_SUCCEEDED(svcGetThreadContext3(&ctx, h))) {
                u64 chain[PROF_DEPTH];
                prof_add(t, ctx.pc.x);
                stack_of(&ctx, chain);
                stack_add(t, chain);
                s_prof_total[t]++;
            }
            svcSetThreadActivity(h, ThreadActivity_Runnable);
        }
        if (armTicksToNs(armGetSystemTick() - last) >= 10000000000ull) {
            static int reports;
            prof_dump(base);
            if (++reports % 6 == 0) run_dump(base);
            last = armGetSystemTick();
        }
    }
}

static void start_perf_log(void)
{
    static Thread samplers[3], reporter;
    u32 mask = app_core_mask();
    int c;
    for (c = 0; c < 3; c++)
        if ((mask & (1u << c))
            && R_SUCCEEDED(threadCreate(&samplers[c], core_sampler, (void *)(intptr_t)c,
                                        NULL, 0x2000, 0x20, c)))
            threadStart(&samplers[c]);
    if (R_SUCCEEDED(threadCreate(&reporter, perf_reporter, NULL, NULL, 0x8000, 0x2C, -2)))
        threadStart(&reporter);
    if (getenv("JSRF_SAMPLE") && atoi(getenv("JSRF_SAMPLE")) > 0) {
        static Thread sampler;
        /* above the engine's threads, so a sample lands when it is due */
        if (R_SUCCEEDED(threadCreate(&sampler, prof_sampler, NULL, NULL, 0x8000, 0x24, -2))) {
            svcSetThreadCoreMask(sampler.handle, 0, app_core_mask());
            threadStart(&sampler);
            fprintf(stderr, "[SWPROF] sampling every 2 ms, reported every 10 s\n");
        }
    }
}

static void *host_thread(void *p)
{
    struct host_call *c = (struct host_call *)p;
    sw_thread_spread("engine", 0);
    c->rc = c->host();
    return NULL;
}

int nv_switch_main(int argc, char **argv, int (*host)(void));
int nv_switch_main(int argc, char **argv, int (*host)(void))
{
    const char *base = SWITCH_BASE;
    char game[1024], save[1024], cfg[1024], tmp[1024], tracks[1024], scale[8];
    struct host_call call;
    pthread_attr_t a;
    pthread_t t;

    if (launched_as_applet()) {
        say_launch_mode_problem();
        return 1;
    }

    /* argv[1], when hbmenu or a forwarder passes one, is the game
     * folder, as on the desktop. Otherwise the standard layout. */
    if (argc > 1 && argv[1] && argv[1][0])
        snprintf(game, sizeof game, "%s", argv[1]);
    else
        snprintf(game, sizeof game, "%s/game", base);
    snprintf(save, sizeof save, "%s/save", base);
    snprintf(cfg, sizeof cfg, "%s/settings", base);
    snprintf(tmp, sizeof tmp, "%s/tmp", base);
    snprintf(tracks, sizeof tracks, "%s/custom_tracks", base);
    mkdir_p(base);
    mkdir_p(game);
    mkdir_p(save);
    mkdir_p(tmp);
    mkdir_p(tracks);
    drop_custom_tracks_readme(tracks);

    open_log(base);
    /* Boot-time save backups: snapshot the save-bearing files before
     * the engine starts (the save_backup block above). After open_log
     * so the report lands in the run log, after the folder move (a
     * constructor) and the options read (another), before the engine
     * thread exists. One log line; the result never steers the boot.
     * save_backups=0 in options.txt turns it off. */
    { const char *e = getenv("JSRF_SAVE_BACKUPS");
      if (!e || strcmp(e, "0")) {
          char stamp[24], report[320];
          time_t now = time(NULL);
          struct tm tmv;
          gmtime_r(&now, &tmv);
          strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
          save_backup_run(base, stamp, 5, report, sizeof report);
          fprintf(stderr, "[SWITCH] save backup: %s\n", report);
      } }
#if defined(JSRF_PGO_GENERATE)
    { extern void jsrf_pgo_start(const char *base); jsrf_pgo_start(base); }
#endif
    { int s = cfg_get_int(cfg, "scale", 1);
      snprintf(scale, sizeof scale, "%d", s >= 1 && s <= 4 ? s : 1);
      setenv(JSRF_SCALE_ENV, scale, 0); }
    setenv("JSRF_GAME_DIR", game, 1);
    setenv("JSRF_SAVE_DIR", save, 1);
    setenv("JSRF_SETTINGS_FILE", cfg, 1);
    setenv("TMPDIR", tmp, 1);
    fprintf(stderr, "[SWITCH] JSRF Encore %s\n[SWITCH] game: %s\n"
                    "[SWITCH] data: %s\n", JSRF_VERSION, game, base);
    /* Build stamp: version + build date + commit, so a submitted log
     * ties to a commit (tools/check_log.py matches this line against
     * the repo's HEAD). */
    fprintf(stderr, "[SWITCH] build %s (%s, commit %s)\n",
            JSRF_VERSION, JSRF_BUILD_DATE, JSRF_BUILD_COMMIT);
    /* The base addr2line offsets in a crash report are relative to. */
    fprintf(stderr, "[SWITCH] module base %p\n", (void *)module_base());
    if (s_move_ran)
        fprintf(stderr, "[SWITCH] moved %d item(s) from " SWITCH_OLD_BASE ", %d left there%s%s",
                s_move_moved, s_move_kept, s_move_kept ? ":\n" : "\n", s_move_left);
    fprintf(stderr, "[SWITCH] options:%s\n", s_env_files ? s_env_seen
            : " none (no options.txt beside the .nro)");
#ifdef JSRF_TP_EL0
    fprintf(stderr, "[SWITCH] thread pointer: TPIDR_EL0\n");
#else
    fprintf(stderr, "[SWITCH] thread pointer: soft (libnx call)\n");
#endif
    /* The game folder is checked before anything below starts a
     * thread or takes the window, so a missing game is a plain
     * screen and a clean exit. The old-folder move has already run
     * (its constructor, before main), so an upgrading player whose
     * game moved never sees this, and applet mode was refused above.
     * The log flusher may be running by now; it is stopped and the
     * log drained before returning. */
    if (say_game_problem(game)) {
        stop_log_flusher();
        log_drain_final();
        return 0;
    }
#if defined(JSRF_DEKO3D)
    /* The debug server: starts only when dkserver=1 in options.txt
     * (JSRF_DKSERVER) asks for it; the call is inert otherwise. Early
     * enough that its log pump covers the whole session. */
    jsrf_debug_server_boot(base);
#endif

#if defined(JSRF_DEKO3D)
    nv2a_dk_loader_start();
#endif
    prepare_game_folder(game);
#if defined(JSRF_DEKO3D)
    char xbe[1100];
    struct stat st;
    snprintf(xbe, sizeof xbe, "%s/default.xbe", game);
    nv2a_dk_install();
    if (stat(xbe, &st) == 0)
        nv2a_dk_build_shaders(xbe);
    else
        nv2a_dk_set_progress(-1);
#endif
    if (chdir(game) != 0)
        fprintf(stderr, "[SWITCH] cannot enter %s: %s\n", game,
                strerror(errno));

    /* The main thread only waits from here on, but it may wait anywhere. */
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 0, app_core_mask());
    clock_check_once();
    clock_floor_step();   /* the boot check: before the engine's first frame */
    start_perf_log();

    call.host = host;
    call.rc = 1;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 16u << 20);
    if (pthread_create(&t, &a, host_thread, &call) != 0) {
        fprintf(stderr, "[SWITCH] no thread for the engine\n");
        pthread_attr_destroy(&a);
        return 1;
    }
    pthread_attr_destroy(&a);
    pthread_join(t, NULL);
#if defined(JSRF_DEKO3D)
    jsrf_debug_server_stop();
#endif
    fprintf(stderr, "[SWITCH] the engine returned %d\n", call.rc);
    return call.rc;
}
