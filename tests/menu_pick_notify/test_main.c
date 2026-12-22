/* Run with: python tests/menu_pick_notify/run.py
 *
 * The Music page's menu-pick publish (port/recomp_manual.c's
 * music_track_step). That consumer is not host-compilable, so this
 * test drives the exact seam it calls after its fabricated PlayBGM
 * returns: xbox_now_playing_notify_id(id), compiled from the real
 * kernel file/mods/path layers, with only the banner publish stubbed
 * and counted. The placement of the call in the consumer itself is
 * covered by the Switch build and the flight re-check, not here.
 *
 * What must hold: one menu-pick play of a pack song that carries a
 * name file publishes exactly once, with the name file's title and
 * artist (the Test Song / Test Artist case from the PR #50 flight,
 * where the pick played and nothing published).
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "kernel/kernel.h"

void xbox_log(int level, const char *subsystem, const char *fmt, ...)
{ (void)level; (void)subsystem; (void)fmt; }
const char *xbox_LookupSymbolicLink(const char *link) { (void)link; return NULL; }

static int s_publish_count;
static char s_last[512];
void recomp_now_playing_publish(const char *artist, const char *title)
{
    s_publish_count++;
    snprintf(s_last, sizeof s_last, "%s|%s",
             artist ? artist : "", title ? title : "");
}
void xbox_now_playing_notify_id(uint32_t id);

static char s_root[512], s_game[512], s_save[512], s_mods[512];

static void mkdirs(const char *path)
{
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(tmp, 0755); *p = '/'; }
    mkdir(tmp, 0755);
}

static void put(const char *dir, const char *rel, const char *text)
{
    char path[512], parent[512];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", dir, rel);
    snprintf(parent, sizeof parent, "%s", path);
    *strrchr(parent, '/') = 0;
    mkdirs(parent);
    f = fopen(path, "wb");
    assert(f);
    fputs(text, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    snprintf(s_root, sizeof s_root, "%s", argv[1]);
    snprintf(s_game, sizeof s_game, "%s/game", s_root);
    snprintf(s_save, sizeof s_save, "%s/save", s_root);
    snprintf(s_mods, sizeof s_mods, "%s/mods", s_root);
    mkdirs(s_game);
    mkdirs(s_save);

    /* The stock song in the game folder, and a pack replacing it with
     * a name file beside it: title on line 1, artist on line 2. */
    put(s_game, "Media/Z_ADX/BGM/concept.adx", "stock concept");
    put(s_mods, "TestPack/Media/Z_ADX/BGM/concept.adx", "pack concept");
    put(s_mods, "TestPack/Media/Z_ADX/BGM/concept.txt", "Test Song\nTest Artist\n");
    xbox_path_init(s_game, s_save);
    assert(xbox_mods_count() == 2);   /* the pack's two files */

    /* The menu pick fires PlayBGM for the concept id (0x26 in the BGM
     * table) and the consumer now calls notify_id with that same id,
     * once, after the call returns. */
    s_publish_count = 0;
    s_last[0] = 0;
    xbox_now_playing_notify_id(0x26);
    assert(s_publish_count == 1);
    assert(!strcmp(s_last, "Test Artist|Test Song"));

    printf("menu pick notify: all checks passed\n");
    return 0;
}
