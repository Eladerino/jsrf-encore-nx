/* Run with: python tests/carrier_names/run.py
 *
 * The name on the Deck when the file that plays is not the file the
 * game asked for. A custom track rides the game's SET 01A stream and
 * the DJ mix rewrites a set's file, so the game's own idea of what is
 * current (sndmgr+0x9C, watched by port/npw_watch.h) names a different
 * song from the one that sounds.
 *
 * What must hold:
 *   - a custom track keeps its own name once the game makes the
 *     carrier current, on the first pick and on every one after it;
 *   - a DJ mix keeps the mix's name once the area's set is current;
 *   - the game's own SET 01A, opened later, is named as itself again;
 *   - a queued carrier that becomes current long after its open still
 *     gets the custom name, with other songs opened in between;
 *   - an ordinary song is named as before;
 *   - with the standing map up (a custom playing), the game asking for
 *     the carrier again gets that custom, a second pick over it gets the
 *     second one's file, and once the map is down, or its file is gone,
 *     the carrier is the game's own.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "kernel/kernel.h"
#if defined(_WIN32)
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#endif
#include "npw_watch.h"

void xbox_log(int level, const char *subsystem, const char *fmt, ...)
{ (void)level; (void)subsystem; (void)fmt; }
const char *xbox_LookupSymbolicLink(const char *link) { (void)link; return NULL; }
static char s_np[512];
void recomp_now_playing_publish(const char *artist, const char *title)
{ snprintf(s_np, sizeof s_np, "%s|%s", artist ? artist : "", title ? title : ""); }
void xbox_now_playing_notify_id(uint32_t id);
int  xbox_now_playing_id_replaced(uint32_t id);
int  xbox_custom_track_on_carrier(char *out, size_t n);
void xbox_custom_track_arm(const char *abs_host_path);
void xbox_custom_track_disarm(void);
void xbox_custom_track_map(const char *abs_host_path);
void xbox_custom_track_unmap(void);
void xbox_music_mix_select(int set);

static char s_root[400];

static void put(const char *rel, const char *text)
{
    char path[512], dir[512], *p;
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", s_root, rel);
    snprintf(dir, sizeof dir, "%s", path);
    for (p = dir + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(dir, 0755); *p = '/'; }
    f = fopen(path, "wb");
    assert(f);
    fputs(text, f);
    fclose(f);
}

/* The guest's stream open: D:\Media\Z_ADX\BGM\<leaf>. */
static void guest_opens(const char *leaf)
{
    char path[256];
    XBOX_ANSI_STRING name;
    XBOX_OBJECT_ATTRIBUTES oa;
    XBOX_IO_STATUS_BLOCK ios;
    HANDLE h = NULL;
    snprintf(path, sizeof path, "D:\\Media\\Z_ADX\\BGM\\%s", leaf);
    name.Buffer = path;
    name.Length = (USHORT)strlen(path);
    name.MaximumLength = (USHORT)(name.Length + 1);
    oa.RootDirectory = NULL;
    oa.ObjectName = &name;
    oa.Attributes = 0;
    assert(xbox_NtCreateFile(&h, XBOX_GENERIC_READ, &oa, &ios, NULL, 0, 0, XBOX_FILE_OPEN,
                             XBOX_FILE_SYNCHRONOUS_IO_NONALERT) == STATUS_SUCCESS);
    assert(xbox_NtClose(h) == STATUS_SUCCESS);
}

static NpwWatch s_w;
static void notify_cb(uint32_t id, void *ctx) { (void)ctx; xbox_now_playing_notify_id(id); }
/* The sound manager's +0x9C holds id for a few frames. */
static void current(int32_t id)
{
    int i;
    for (i = 0; i < 4; i++) npw_watch_frame(&s_w, 0x10E9A20u, id, notify_cb, NULL);
}

/* The map as the fire sites leave it once a custom has started. */
static void stands(const char *leaf)
{
    char abs[512];
    snprintf(abs, sizeof abs, "%s/custom_tracks/%s", s_root, leaf);
    xbox_custom_track_map(abs);
}

/* What music_custom_step does: arm, PlayBGM(SET 01A), disarm. */
static void plays_custom(const char *leaf)
{
    char abs[512];
    snprintf(abs, sizeof abs, "%s/custom_tracks/%s", s_root, leaf);
    xbox_custom_track_arm(abs);
    guest_opens("s_set_01a.adx");
    xbox_custom_track_disarm();
}

static void expect(const char *want)
{
    if (strcmp(s_np, want)) {
        fprintf(stderr, "the Deck shows \"%s\", want \"%s\"\n", s_np, want);
        exit(1);
    }
}

int main(int argc, char **argv)
{
    static const char *k_leaf[] = { "g_park", "aisle10", "s_set_01a", "s_set_03a", "s_set_05a", NULL };
    char game[512], save[512], rel[640];
    int i;
    assert(argc == 2);
    snprintf(s_root, sizeof s_root, "%s", argv[1]);
    snprintf(game, sizeof game, "%s/game", s_root);
    snprintf(save, sizeof save, "%s/save", s_root);
    for (i = 0; k_leaf[i]; i++) {
        snprintf(rel, sizeof rel, "game/Media/Z_ADX/BGM/%s.adx", k_leaf[i]);
        put(rel, "stock");
    }
    put("save/x", "");
    /* a pack from the web keeps the game's own file names */
    put("custom_tracks/aisle10.adx", "one");
    put("custom_tracks/aisle10.txt", "Acquire\n2 Mello\n");
    put("custom_tracks/koto.adx", "two");
    put("custom_tracks/koto.txt", "Last Hoorah\n");
    put("custom_tracks/plain.adx", "three");
    xbox_path_init(game, save);
    npw_watch_init(&s_w);
    current(-1);

    /* an ordinary song */
    guest_opens("g_park.adx"); current(0x1E);
    expect("Jet Set Radio Future|Garage Theme");

    /* the first custom pick: the carrier becomes current after it */
    plays_custom("aisle10.adx");
    expect("2 Mello|Acquire");
    current(0x3C);
    expect("2 Mello|Acquire");
    assert(xbox_now_playing_id_replaced(0x3C) && !xbox_now_playing_id_replaced(0x1E));
    assert(xbox_custom_track_on_carrier(rel, 5) && !strncmp(rel, s_root, 4));

    /* the second: the carrier is current already */
    plays_custom("koto.adx"); current(0x3C);
    expect("|Last Hoorah");

    /* no name file: the file name, as before */
    plays_custom("plain.adx"); current(0x3C);
    expect("|plain.adx");

    /* the stock Aisle 10 is still itself */
    guest_opens("aisle10.adx"); current(0x1F);
    expect("Scapegoat Wax|Aisle 10");

    /* the game's own SET 01A, later */
    guest_opens("s_set_01a.adx"); current(0x3C);
    expect("Professor K|DJ Mix 01A");
    assert(!xbox_now_playing_id_replaced(0x3C) && !xbox_custom_track_on_carrier(rel, sizeof rel));

    /* a DJ mix over an area's own set (choice 9 is 05A) */
    xbox_music_mix_select(9);
    guest_opens("s_set_03a.adx");
    expect("Professor K|DJ Mix 05A");
    current(0x40);
    expect("Professor K|DJ Mix 05A");
    xbox_music_mix_select(0);
    current(-1);
    guest_opens("s_set_03a.adx"); current(0x40);
    expect("Professor K|DJ Mix 03A");

    /* a queued carrier: opened now, current only after another song
     * has been opened (the game's cross-fade queue, +0xB8) */
    plays_custom("aisle10.adx");
    guest_opens("g_park.adx"); current(0x1E);
    expect("Jet Set Radio Future|Garage Theme");
    current(0x3C);
    expect("2 Mello|Acquire");

    /* the standing map: the game asks for its carrier again */
    stands("aisle10.adx");
    guest_opens("g_park.adx"); guest_opens("s_set_01a.adx"); current(0x3C);
    expect("2 Mello|Acquire");
    /* a second custom over the first: its own file, not the first one's */
    plays_custom("koto.adx"); current(0x3C);
    expect("|Last Hoorah");
    assert(xbox_custom_track_on_carrier(rel, sizeof rel) && strstr(rel, "koto.adx"));
    stands("koto.adx");
    guest_opens("s_set_01a.adx");
    expect("|Last Hoorah");
    /* down again, or with its file gone: the game's own */
    xbox_custom_track_unmap();
    guest_opens("s_set_01a.adx"); current(-1); current(0x3C);
    expect("Professor K|DJ Mix 01A");
    stands("not-there.adx");
    guest_opens("s_set_01a.adx"); current(-1); current(0x3C);
    expect("Professor K|DJ Mix 01A");
    assert(!xbox_custom_track_on_carrier(rel, sizeof rel));

    printf("carrier names: all checks passed\n");
    return 0;
}
