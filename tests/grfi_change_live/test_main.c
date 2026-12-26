/* The steps from port/recomp_manual.c, with a game made of a few arrays. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "grfi_change.h"
#include "grfi_random.h"
#include "phone_tags.h"
#include "grfi_live.h"
#include "nv2a_rewritten.h"
#include <unistd.h>

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("%s:%d: %s\n", __func__, __LINE__, #x); } } while (0)

/* ---- the game */
static uint32_t g_mem[0x200000];                /* 8 MiB from address 0; D3D's own memory is the top half */
#define MEM32(a) g_mem[(uint32_t)(a) / 4u]
static int xbox_guest_span(uint32_t a, uint32_t n) { return a && a + n <= sizeof g_mem; }
#define GM 0x10000u
#define FLOW 0x20000u
#define PLAYER 0x30000u
#undef GRFI_SLOTOBJ_VA
#define GRFI_SLOTOBJ_VA 0x40000u
#define GRFI_SCREEN_IDX 0x55u
#define GRFI_SIZES_VA 0x50000u
#define GRFIC_FLOW_STATE   0x5Cu
#define GRFIC_FLOW_MISSION 0x58u
#define GRFIC_FLOW_BUSY    0x1038u
#define GRFIC_FLOW_SPAN    0x1070u
#define GRFIC_MISSION_TITLE 0x5Au
#define GRFIC_ST_PLAY      15u
#define CHR_MOVE           0xE50u
#define g_xbox_mem_offset  g_mem
#define xbox_guest_readable xbox_guest_span
#define GRFI_OBJ7_SHEETS_IN 0x18B0u
#define GRFI_OBJ7_SHEETS_VS 0x18B4u
#define GRFI_SHEET_KEY   0x102u
#define GRFI_TEXKEYS_VA  0x60000u
#define GRFI_TEXTAB_VA   0x61000u
#define GRFI_CONTIG_BASE 0x400000u
#define OBJ7 0x70000u
#define GRFIC_CHR_SPRAY    0xE3Cu
#define GRFIC_VAR_PAUSE_KIND 0x1B3u
#define GRFIC_VAR_COUNTDOWN  0x1B4u
#define GRFIC_PAUSE_FULL   0x80000000u
#define GRFIC_PAUSE_RACE   0x40000000u
#define GRFI_OBJ7_BUSY   0x44u
#define GRFI_OBJ7_ACTION 0x48u

static double g_now = 10;
static double pad_now(void) { return g_now; }
static double jsrf_now(void) { return g_now; }
static int cell[5][2], saved_kind[GRFI_SLOTS], probes, most_probes, busy7, allocs, no_room, at_slot;
static int grfi_guest_ready(void) { return 1; }
static void sub_0003A820(void) {}
static void sub_0003A870(void) {}
static void sub_0003A7F0(void) {}
static void sub_0003A840(void) {}
static volatile int s_grfi_running, s_grfi_remove_pending, s_grfi_watch_jtx;
static double s_grfi_scan_t0 = -1;
static struct { uint32_t scratch; } s_grfi_bufs;
static int grfi_buffers_up(uint32_t n) { (void)n; allocs++; if (no_room) return 0; s_grfi_bufs.scratch = 0x100; return 1; }
static const char *grfi_ledger_path(void) { return ""; }
static int ledger(const char *p, grfi_ledger_entry *e, int n) { (void)p; (void)e; (void)n; return 0; }
#define grfi_ledger_read ledger
static int grfi_save_probe(int slot, uint32_t disp) { (void)disp; probes++; at_slot = slot; CHECK(s_grfi_running); return saved_kind[slot] >= 0; }
static void grfi_folder_of_path(char *o, size_t n) { snprintf(o, n, "%d", at_slot); }
/* A real file per saved design, as long as a real save.dat (well past any
 * header buffer), whose first byte is its size class: the header read must
 * cope with a file longer than what it reads (the 0.2.35-test log). */
int xbox_host_path(const char *a, char *o, size_t n)
{
    static unsigned char body[0x6A00];
    FILE *f;
    if (!strncmp(a, "Z:\\Media\\Mark\\DEFAULT\\", 22)) {      /* the cache drive: called from the reader's thread */
        snprintf(o, n, "%s/%s", getenv("GRFI_LIVE_DIR") ? getenv("GRFI_LIVE_DIR") : ".", a + 22);
        return 1;
    }
    snprintf(o, n, "%s/save-%d.dat", getenv("GRFI_LIVE_DIR") ? getenv("GRFI_LIVE_DIR") : ".", at_slot);
    if (saved_kind[at_slot] < 0) { remove(o); return 1; }
    memset(body, 0x5A, sizeof body);
    body[0] = (unsigned char)saved_kind[at_slot];
    if (!(f = fopen(o, "wb"))) return 0;
    fwrite(body, 1, sizeof body, f);
    fclose(f);
    return 1;
}
static int grfi_slot_value_guest(void *c, int p, int r, int col) { (void)c; CHECK(!p && !r); return cell[col][0]; }
static int grfi_slot_custom_guest(void *c, int p, int r, int col) { (void)c; CHECK(!p && !r); return cell[col][1]; }
static void grfi_slot_restore_guest(void *c, int p, int r, int col, int v) { (void)c; (void)p; (void)r; cell[col][0] = v; }
static void grfi_slot_setflag_guest(void *c, int p, int r, int col, int v) { (void)c; (void)p; (void)r; cell[col][1] = v; }
static int grfi_change_scene(uint32_t *gm, uint32_t *pl) { *gm = GM; *pl = PLAYER; return 1; }
static int grfi_obj7_idle(void) { return !busy7; }
static uint32_t grfi_obj7_ptr(void) { return OBJ7; }
static uint32_t g_block = GRFI_SHEET_BYTES;
static uint32_t xbox_ContiguousBlockSize(uint32_t va) { return va == GRFI_CONTIG_BASE + 0x40000u || va == GRFI_CONTIG_BASE + 0x200000u ? g_block : 0; }

/* The drive: every design's canvas is its own, byte by byte. */
static uint8_t ink(int custom, int value, size_t i) { return (uint8_t)(value * 7 + custom * 101 + i * 13 + (i >> 8) * 5); }
static int g_gone, g_slow, g_short, g_other;    /* the file isn't there; reads take a while; the save is cut; or another size's */
static const uint32_t k_start[5] = { 0x9C + 0x800 + 0x8000 + 0x10000, 0x9C + 0x800 + 0x8000 + 0x10000,       /* the sizes' tables, below */
    0x9C + 0xC00 + 0x40000 + 0x80000, 0x9C + 0x1000 + 0x40000 + 0x80000, 0x9C + 0x2000 + 0x80000 + 0x100000 };
static const uint32_t k_pixels[5] = { 0x4000, 0x4000, 0x20000, 0x20000, 0x40000 };
uint8_t *phone_file_part(const char *path, size_t at, size_t len, size_t *n)
{
    int size, item, slot, custom = 0;
    size_t whole, start = 0, i;
    uint8_t *b;
    if (__atomic_load_n(&g_slow, __ATOMIC_ACQUIRE)) usleep(30000);
    if (__atomic_load_n(&g_gone, __ATOMIC_ACQUIRE)) return NULL;
    if (sscanf(path, "D:\\Media\\Mark\\TEX\\grf_%d_%d.prs", &size, &item) == 2) { slot = size * 28 + item - 1; whole = ph_tag_bytes(size); }
    else if (sscanf(path, "U:\\%d\\save.dat", &slot) == 1) { custom = 1; size = saved_kind[slot]; start = k_start[size]; whole = start + k_pixels[size] + 0x2E0 - __atomic_load_n(&g_short, __ATOMIC_ACQUIRE); }
    else return NULL;
    if (at >= whole) return NULL;
    if (len > whole - at) len = whole - at;
    b = malloc(len);
    for (i = 0; i < len; i++) {
        const size_t p = at + i;
        b[i] = custom && p < 16 ? (p == 0 ? size + __atomic_load_n(&g_other, __ATOMIC_ACQUIRE) : p >= 4 && p < 8 ? "JSRF"[p - 4] : 0) : ink(custom, slot, p - start);
    }
    *n = len;
    return b;
}
static int grfi_watch_on(void) { return 0; }

/* RANDOM GRAFFITI (Phase 1): the shuffle's settings, stood in for
 * here with the switch off -- the step's span calls the service,
 * which reads them, and this harness exercises the change, not
 * the shuffle. */
static int grfi_random_on(void) { return 0; }
static int grfi_random_src(void) { return 2; }

/* PER-SPOT TAGS (Phase 2): the spots step the change step calls is
 * defined with its own section, outside this harness's cuts; it
 * stands in as a no-op here -- this harness exercises the change,
 * and the spots step has its own suite (tests/grfi_spots). */
static void grfi_spots_step(uint32_t flow, double now, int scene_ok,
                            int in_play, const grfi_change_env *env)
{ (void)flow; (void)now; (void)scene_ok; (void)in_play; (void)env; }

#include "lists.inc"
#include "sheets.inc"
static void grfi_change_step(uint32_t flow, double now, int pad_down);
#include "step.inc"

static int g_pad;
static void run(int n)
{
    while (n-- > 0) {
        probes = 0;
        g_now += 1 / 60.;
        grfi_change_step(FLOW, g_now, g_pad);
        if (probes > most_probes) most_probes = probes;
        CHECK(!s_grfi_running);
    }
}
/* until a pick has ended, however long its file takes */
static int settle(void)
{
    int i;
    for (i = 0; i < 400 && recomp_grfi_change_result() == 1; i++) { run(1); if (recomp_grfi_change_result() == 1) usleep(1000); }
    return recomp_grfi_change_result();
}
static void sleep_to_ready(void) { int i; for (i = 0; i < 2000 && grfi_live_state() == GRFI_LIVE_BUSY; i++) usleep(1000); }

/* The two sheets, live and cached, and what they ought to hold. */
static uint8_t want[2][GRFI_SHEET_BYTES];
static uint8_t *live(int s) { return (uint8_t *)g_mem + GRFI_CONTIG_BASE + (s ? 0x200000u : 0x40000u); }
static int cached_is(int s)
{
    static uint8_t got[GRFI_SHEET_BYTES + 1];
    char path[600];
    FILE *f;
    size_t n;
    snprintf(path, sizeof path, "%s/JSRF_TEXS%d.JTX", getenv("GRFI_LIVE_DIR"), s);
    if (!(f = fopen(path, "rb"))) return 0;
    n = fread(got, 1, sizeof got, f);
    fclose(f);
    return n == GRFI_SHEET_BYTES && !memcmp(got, want[s], n);
}
static void cache_file(int s, size_t n)         /* n 0: none */
{
    char path[600];
    FILE *f;
    snprintf(path, sizeof path, "%s/JSRF_TEXS%d.JTX", getenv("GRFI_LIVE_DIR"), s);
    if (!n) { remove(path); return; }
    f = fopen(path, "wb");
    fwrite(want[s], 1, n, f);
    fclose(f);
}
static void sheets(void)
{
    size_t i;
    int s;
    for (s = 0; s < 2; s++) {
        for (i = 0; i < GRFI_SHEET_BYTES; i++) want[s][i] = (uint8_t)(i * 31 + (i >> 12) + s);
        memcpy(live(s), want[s], GRFI_SHEET_BYTES);
        cache_file(s, GRFI_SHEET_BYTES);
        /* key -> node -> handle -> texture -> data; another key shares the bucket */
        MEM32(GRFI_TEXKEYS_VA + (2 + s) * 4) = 0x62000 + s * 0x100;
        MEM32(0x62000 + s * 0x100) = 0x302 + s; MEM32(0x62010 + s * 0x100) = 0x62020 + s * 0x100;
        MEM32(0x62020 + s * 0x100) = 0x102 + s; MEM32(0x62028 + s * 0x100) = 5 + s; MEM32(0x62030 + s * 0x100) = 0;
        MEM32(0x63000 + (5 + s) * 4) = 0x64000 + s * 0x20;
        MEM32(0x64004 + s * 0x20) = s ? 0x200000 : 0x40000;
        MEM32(0x6400C + s * 0x20) = 0x0AA10E29;
    }
    MEM32(GRFI_TEXTAB_VA) = 0x63000; MEM32(GRFI_TEXTAB_VA + 8) = 7;
    MEM32(OBJ7 + GRFI_OBJ7_SHEETS_IN) = 1; MEM32(OBJ7 + GRFI_OBJ7_SHEETS_VS) = 0;
}
/* A design where the game's own builder copies it: units of 128 x 128 texels. */
static void put(int size, int custom, int value)
{
    static const int unit[5][4] = { { 7, 0, 1, 1 }, { 7, 1, 1, 1 }, { 4, 0, 3, 2 }, { 0, 0, 4, 2 }, { 0, 0, 8, 2 } };
    const int *u = unit[size];
    size_t i = 0, row, col;
    for (row = u[1] * 32; row < (size_t)(u[1] + u[3]) * 32; row++)
        for (col = u[0] * 512; col < (size_t)(u[0] + u[2]) * 512; col++) want[size == 4][row * 4096 + col] = ink(custom, value, i++);
}
static int walls(void) { return !memcmp(live(0), want[0], GRFI_SHEET_BYTES) && !memcmp(live(1), want[1], GRFI_SHEET_BYTES); }
static int both(void) { grfi_live_settle(); return walls() && cached_is(0) && cached_is(1); }

static const char *name(int c, int i) { static char b[48]; return recomp_grfi_change_design_label(c, i, b, sizeof b) ? b : "-"; }

int main(void)
{
    int i;
    for (i = 0; i < GRFI_SLOTS; i++) saved_kind[i] = -1;
    saved_kind[41] = 2; saved_kind[43] = 2; saved_kind[7] = 0; saved_kind[GRFI_SLOTS - 1] = 4;
    for (i = 0; i < 5; i++) cell[i][0] = i * 28;
    sheets();
    MEM32(GRFI_SLOTOBJ_VA + 0xF8) = 0xF;                        /* SS 1 to 4 */
    MEM32(GRFI_SLOTOBJ_VA + 0xF8 + 4) = 0xFu << 24;             /* M (56 to 59) */
    MEM32(FLOW + GRFIC_FLOW_STATE) = 15; MEM32(PLAYER + CHR_MOVE) = 1;
    MEM32(GM + 0x7868u + GRFIC_VAR_PAUSE_KIND * 4) = GRFIC_PAUSE_FULL;

    /* nothing asked: it reads them by itself once in play, a few at a time */
    CHECK(!recomp_grfi_change_can() && !recomp_grfi_change_ready() && recomp_grfi_change_result() == 0);
    run(1); CHECK(recomp_grfi_change_can() && !recomp_grfi_change_ready());
    run(20); CHECK(!recomp_grfi_change_ready() && recomp_grfi_change_design_count(2) == 0);
    run(20); CHECK(recomp_grfi_change_ready() && most_probes == 8);
    CHECK(recomp_grfi_change_design_count(0) == 5 && recomp_grfi_change_design_count(2) == 6 && recomp_grfi_change_design_count(4) == 1);
    CHECK(!strcmp(name(2, 0), "No. 1") && !strcmp(name(2, 4), "GRAFFITI042") && !strcmp(name(2, 5), "GRAFFITI044"));
    CHECK(recomp_grfi_change_design_current(2) == 0);
    run(200); probes = 0; run(1); CHECK(probes == 0);           /* and then leaves the drive alone */
    {   /* where the phone finds each one's picture: the game's by number, a save's by its folder and place in it */
        PhoneTagKey k;
        const uint32_t b = GRFI_SIZES_VA + 32;
        CHECK(recomp_grfi_change_design_key(2, 3, &k) && k.size == 2 && k.value == 59 && !k.custom);
        CHECK(!recomp_grfi_change_design_key(2, 4, &k));        /* the game's own table of block sizes isn't there */
        for (i = 0; i < 5; i++) {
            static const uint32_t part[5][4] = { { 0x800, 0x10000, 0x8000, 0x4000 }, { 0x800, 0x10000, 0x8000, 0x4000 }, { 0xC00, 0x80000, 0x40000, 0x20000 },
                                                 { 0x1000, 0x80000, 0x40000, 0x20000 }, { 0x2000, 0x100000, 0x80000, 0x40000 } };
            memcpy(&MEM32(GRFI_SIZES_VA + i * 16), part[i], 16);
        }
        CHECK(recomp_grfi_change_design_key(2, 4, &k) && k.custom && k.value == 41 && !strcmp(k.folder, "41") && k.at == 0x9C + 0xC00 + 0x40000 + 0x80000);
        CHECK(recomp_grfi_change_design_key(2, 5, &k) && !strcmp(k.folder, "43"));
        MEM32(b + 12) = 0x100; CHECK(!recomp_grfi_change_design_key(2, 4, &k)); MEM32(b + 12) = 0x20000;
        MEM32(b) = 0xFFFFFFF0u; CHECK(!recomp_grfi_change_design_key(2, 4, &k)); MEM32(b) = 0xC00;
        CHECK(!recomp_grfi_change_design_key(2, 6, &k) && !recomp_grfi_change_design_key(2, -1, &k) && !recomp_grfi_change_design_key(5, 0, &k) && !recomp_grfi_change_design_key(-1, 0, &k));
    }

    /* a change: on the walls as soon as its file is read, a button held or not, a rail or not */
    g_pad = 1; MEM32(PLAYER + CHR_MOVE) = 9; recomp_grfi_change_request(2, 4);
    CHECK(recomp_grfi_change_result() == 1);
    CHECK(settle() == 2 && cell[2][0] == 41 && cell[2][1] == 1);
    put(2, 1, 41); CHECK(both());
    g_pad = 0; MEM32(PLAYER + CHR_MOVE) = 1;
    CHECK(recomp_grfi_change_design_current(2) == 0);           /* the list held still until it's asked to move on */
    recomp_grfi_change_refresh(); CHECK(recomp_grfi_change_design_current(2) == 4);
    {   /* and the renderer is told which bytes */
        uint32_t va = 0, n = 0;
        CHECK(nv2a_rewritten_take(&va, &n) && va == GRFI_CONTIG_BASE + 0x40000 && n == 64 * 4096 && !nv2a_rewritten_take(&va, &n));
    }

    /* every size, the game's own and the player's, one after another and one over another */
    for (i = 0; i < 5; i++) saved_kind[50 + i] = i;
    for (i = 0; i < 8; i++) MEM32(GRFI_SLOTOBJ_VA + 0xF8 + i * 4) = 0xFFFFFFFFu;
    recomp_grfi_change_seed(); run(60); recomp_grfi_change_seed();
    for (i = 0; i < 15; i++) {
        const int size = i % 5, mine = i / 5 == 1, at = mine ? recomp_grfi_change_design_count(size) - 1 : i < 5 ? 27 : 3;
        const int value = mine ? (size == 4 ? GRFI_SLOTS - 1 : 50 + size) : size * 28 + at;
        recomp_grfi_change_request(size, at);
        CHECK(settle() == 2 && cell[size][0] == value && cell[size][1] == mine);
        put(size, mine, value); CHECK(both());
    }
    for (i = 0; i < 5; i++) { recomp_grfi_change_request(i, 9); CHECK(settle() == 2); put(i, 0, i * 28 + 9); }     /* no wait for the cache drive */
    CHECK(both());

    /* a wall being sprayed keeps its design until it's done; not for ever */
    MEM32(PLAYER + GRFIC_CHR_SPRAY) = 1; recomp_grfi_change_request(3, 1); run(1); sleep_to_ready(); run(600);
    CHECK(recomp_grfi_change_result() == 1 && cell[3][0] == 84 + 9 && both());
    MEM32(PLAYER + GRFIC_CHR_SPRAY) = 0; run(1); CHECK(recomp_grfi_change_result() == 2); put(3, 0, 85); CHECK(both());
    MEM32(PLAYER + GRFIC_CHR_SPRAY) = 1; recomp_grfi_change_request(3, 2); run(1); sleep_to_ready(); run(1210);
    CHECK(recomp_grfi_change_result() == 3 && cell[3][0] == 85); MEM32(PLAYER + GRFIC_CHR_SPRAY) = 0; run(10); CHECK(cell[3][0] == 85 && both());

    /* a load going on, or a race: three seconds, then nothing changed; the next pick is not held up */
    busy7 = 1; recomp_grfi_change_request(0, 1); run(1); sleep_to_ready(); run(170); CHECK(recomp_grfi_change_result() == 1);
    run(20); CHECK(recomp_grfi_change_result() == 3 && cell[0][0] == 9 && both());
    busy7 = 0; run(300); CHECK(cell[0][0] == 9);
    recomp_grfi_change_request(0, 2); CHECK(settle() == 2); put(0, 0, 2); CHECK(both());

    /* a drive that takes its time, and leaving play while the cached sheet is being written */
    __atomic_store_n(&g_slow, 1, __ATOMIC_RELEASE); recomp_grfi_change_request(4, 1); run(1); CHECK(recomp_grfi_change_result() == 1 && cell[4][0] == 121);
    CHECK(settle() == 2); __atomic_store_n(&g_slow, 0, __ATOMIC_RELEASE); put(4, 0, 113);
    MEM32(FLOW + GRFIC_FLOW_STATE) = 93; run(1); CHECK(grfi_live_state() == GRFI_LIVE_IDLE && walls() && cached_is(1));
    MEM32(FLOW + GRFIC_FLOW_STATE) = 15;

    /* not there, cut short, another size's, or no longer unlocked: nothing changed anywhere */
    __atomic_store_n(&g_gone, 1, __ATOMIC_RELEASE); recomp_grfi_change_request(0, 1); CHECK(settle() == 4); __atomic_store_n(&g_gone, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_short, 1, __ATOMIC_RELEASE); recomp_grfi_change_request(1, 28); CHECK(settle() == 4); __atomic_store_n(&g_short, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_short, -1, __ATOMIC_RELEASE); recomp_grfi_change_request(1, 28); CHECK(settle() == 4); __atomic_store_n(&g_short, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_other, 1, __ATOMIC_RELEASE); recomp_grfi_change_request(1, 28); CHECK(settle() == 4); __atomic_store_n(&g_other, 0, __ATOMIC_RELEASE);
    MEM32(GRFI_SLOTOBJ_VA + 0xF8) &= ~2u; recomp_grfi_change_request(0, 1); CHECK(settle() == 4); MEM32(GRFI_SLOTOBJ_VA + 0xF8) |= 2u;
    CHECK(cell[0][0] == 2 && cell[1][0] == 37 && !cell[1][1] && both());

    /* the live sheet isn't what we know: the choice and the cached sheet are kept, and it says a load is needed */
    for (i = 0; i < 8; i++) {
        static uint32_t *const w[8] = { &MEM32(OBJ7 + GRFI_OBJ7_SHEETS_IN), &MEM32(OBJ7 + GRFI_OBJ7_SHEETS_VS), &MEM32(0x62020), &MEM32(0x62028),
                                        &MEM32(0x63014), &MEM32(0x6400C), &MEM32(0x64004), &MEM32(0x62010) };
        static const uint32_t bad[8] = { 0, 1, 0x777, 7, 0, 0x0AA10C29, 0x41000, 0x62000 };     /* the last: a chain that goes round */
        const uint32_t was = *w[i];
        *w[i] = bad[i]; recomp_grfi_change_request(1, i); CHECK(settle() == 5 && cell[1][0] == 28 + i); *w[i] = was;
        put(1, 0, 28 + i);
        CHECK(memcmp(live(0), want[0], GRFI_SHEET_BYTES)); grfi_live_settle(); CHECK(cached_is(0));
        memcpy(live(0), want[0], GRFI_SHEET_BYTES);
    }
    g_block = GRFI_SHEET_BYTES - 1; recomp_grfi_change_request(1, 20); CHECK(settle() == 5); g_block = GRFI_SHEET_BYTES;
    put(1, 0, 48); memcpy(live(0), want[0], GRFI_SHEET_BYTES); CHECK(both());

    /* no cached sheet, or one of another length: the walls change, and the file is left as it was */
    cache_file(0, 0); recomp_grfi_change_request(1, 3); CHECK(settle() == 2); put(1, 0, 31); grfi_live_settle(); CHECK(walls() && !cached_is(0));
    cache_file(0, 5000); recomp_grfi_change_request(1, 4); CHECK(settle() == 2); put(1, 0, 32); grfi_live_settle(); CHECK(walls() && !cached_is(0));
    cache_file(0, GRFI_SHEET_BYTES); CHECK(both());

    /* back to the lists the rest of this goes by */
    for (i = 0; i < 8; i++) MEM32(GRFI_SLOTOBJ_VA + 0xF8 + i * 4) = 0;
    MEM32(GRFI_SLOTOBJ_VA + 0xF8) = 0xF; MEM32(GRFI_SLOTOBJ_VA + 0xF8 + 4) = 0xFu << 24;
    for (i = 0; i < 5; i++) saved_kind[50 + i] = -1;

    /* a design made or taken out: seen after the next ask, never in the middle of a list */
    recomp_grfi_change_seed(); run(60); recomp_grfi_change_seed(); run(60);
    saved_kind[3] = 2; recomp_grfi_change_seed(); run(60);
    CHECK(recomp_grfi_change_design_count(2) == 6 && !strcmp(name(2, 4), "GRAFFITI042"));
    recomp_grfi_change_seed(); CHECK(recomp_grfi_change_design_count(2) == 7 && !strcmp(name(2, 4), "GRAFFITI004"));
    run(60);

    /* the game's own graffiti screen: nothing while it is up, a fresh read after */
    MEM32(GM + 0x7868u + GRFI_SCREEN_IDX * 4) = 1; most_probes = 0; saved_kind[3] = -1; cell[1][0] = 30;
    run(60); CHECK(!recomp_grfi_change_can() && !most_probes);
    MEM32(GM + 0x7868u + GRFI_SCREEN_IDX * 4) = 0; run(60); CHECK(most_probes == 8);
    recomp_grfi_change_refresh(); CHECK(recomp_grfi_change_design_count(2) == 6);

    /* an unlock shows within a second or so, with no reads of the drive */
    MEM32(GRFI_SLOTOBJ_VA + 0xF8) = 0x1F; most_probes = 0; run(70); recomp_grfi_change_refresh();
    CHECK(!most_probes && recomp_grfi_change_design_count(0) == 6);

    /* the importer is busy: it waits its turn */
    recomp_grfi_change_seed(); s_grfi_running = 1; probes = 0; g_now += 1; grfi_change_step(FLOW, g_now, 0); CHECK(!probes); s_grfi_running = 0;
    run(60);

    /* no memory for its buffers: not a try every step */
    s_grfi_bufs.scratch = 0; no_room = 1; allocs = 0; recomp_grfi_change_seed(); run(300); CHECK(allocs == 1);
    no_room = 0; run(400); CHECK(allocs == 2 && s_grfi_change_scan_slot < 0);

    printf("grfi_change_live: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
