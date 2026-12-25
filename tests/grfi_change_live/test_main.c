/* The steps from port/recomp_manual.c, with a game made of a few arrays. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "grfi_change.h"
#include "phone_tags.h"

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("%s:%d: %s\n", __func__, __LINE__, #x); } } while (0)

/* ---- the game */
static uint32_t g_mem[0x40000];                 /* 1 MiB from address 0 */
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
#define GRFIC_CHR_MOVE     0xE50u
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
static int xbox_host_path(const char *a, char *o, size_t n)
{
    static unsigned char body[0x6A00];
    FILE *f;
    (void)a;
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
static int g_there = 1;
static int grfi_change_revalidate(grfi_pick p, int c) { (void)p; (void)c; return g_there; }
static int grfi_obj7_idle(void) { return !busy7; }
static uint32_t grfi_obj7_ptr(void) { return 0; }
static int grfi_watch_on(void) { return 0; }

#include "lists.inc"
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
static const char *name(int c, int i) { static char b[48]; return recomp_grfi_change_design_label(c, i, b, sizeof b) ? b : "-"; }

int main(void)
{
    int i;
    for (i = 0; i < GRFI_SLOTS; i++) saved_kind[i] = -1;
    saved_kind[41] = 2; saved_kind[43] = 2; saved_kind[7] = 0; saved_kind[GRFI_SLOTS - 1] = 4;
    for (i = 0; i < 5; i++) cell[i][0] = i * 28;
    MEM32(GRFI_SLOTOBJ_VA + 0xF8) = 0xF;                        /* SS 1 to 4 */
    MEM32(GRFI_SLOTOBJ_VA + 0xF8 + 4) = 0xFu << 24;             /* M (56 to 59) */
    MEM32(FLOW + GRFIC_FLOW_STATE) = 15; MEM32(PLAYER + GRFIC_CHR_MOVE) = 1;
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
        MEM32(b) = 0xC00; MEM32(b + 4) = 0x80000; MEM32(b + 8) = 0x40000; MEM32(b + 12) = 0x20000;
        CHECK(recomp_grfi_change_design_key(2, 4, &k) && k.custom && k.value == 41 && !strcmp(k.folder, "41") && k.at == 0x9C + 0xC00 + 0x40000 + 0x80000);
        CHECK(recomp_grfi_change_design_key(2, 5, &k) && !strcmp(k.folder, "43"));
        MEM32(b + 12) = 0x100; CHECK(!recomp_grfi_change_design_key(2, 4, &k)); MEM32(b + 12) = 0x20000;
        MEM32(b) = 0xFFFFFFF0u; CHECK(!recomp_grfi_change_design_key(2, 4, &k));
        CHECK(!recomp_grfi_change_design_key(2, 6, &k) && !recomp_grfi_change_design_key(2, -1, &k) && !recomp_grfi_change_design_key(5, 0, &k) && !recomp_grfi_change_design_key(-1, 0, &k));
    }

    /* a change: waits for the button to come up, lands, and says so */
    g_pad = 1; recomp_grfi_change_request(2, 4);
    CHECK(recomp_grfi_change_result() == 1);
    run(30); CHECK(recomp_grfi_change_result() == 1 && cell[2][1] == 0);
    g_pad = 0; run(1);
    CHECK(recomp_grfi_change_result() == 2 && cell[2][0] == 41 && cell[2][1] == 1);
    CHECK(recomp_grfi_change_design_current(2) == 0);           /* the list held still until it's asked to move on */
    recomp_grfi_change_refresh(); CHECK(recomp_grfi_change_design_current(2) == 4);

    /* no safe moment in three seconds; the design gone meanwhile */
    MEM32(PLAYER + GRFIC_CHR_MOVE) = 9; recomp_grfi_change_request(0, 1); run(170); CHECK(recomp_grfi_change_result() == 1);
    run(20); CHECK(recomp_grfi_change_result() == 3 && cell[0][0] == 0);
    MEM32(PLAYER + GRFIC_CHR_MOVE) = 1; run(300); CHECK(cell[0][0] == 0);
    g_there = 0; recomp_grfi_change_request(0, 1); run(1); CHECK(recomp_grfi_change_result() == 4 && cell[0][0] == 0); g_there = 1;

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
