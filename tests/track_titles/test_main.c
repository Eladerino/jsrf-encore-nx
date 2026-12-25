/* Run with: python tests/track_titles/run.py
 *
 * The Encore Studio track-titles reader (the titles.txt dictionary
 * beside xbox_now_playing_notify_custom in src/kernel/kernel_file.c).
 * Compiles the real path, mods and file layers; only logging, the
 * symbolic-link table and the now-playing banner are stubbed, and
 * the banner stub records what would have been published. Each case
 * runs as its own process (run.py) with a fresh folder, because the
 * reader loads its table once per session by design.
 *
 * What must hold (the spec's game-side list):
 *   - a mapped title publishes, artist empty; a name file beside the
 *     track (what the phone's naming step writes) wins over it, and is
 *     read again at every start, so a new name needs no restart;
 *   - titles.txt and README.txt are never the name files of a
 *     titles.adx or a readme.adx;
 *   - no entry, no table, a bad version line, a key before the
 *     first section, a garbage line, or a table over 256 KB all
 *     publish the full leaf verbatim -- .adx and underscores on;
 *   - the leaf match folds ASCII case, and a duplicate folded leaf
 *     keeps the first entry;
 *   - an entry with no title, or a title over 191 bytes, is skipped
 *     on its own while the rest of the table still resolves; a
 *     191-byte title resolves whole;
 *   - at most 64 entries load; entry 65 does not resolve;
 *   - an entry for a file that is never served is ignored;
 *   - a card entry naming a base leaf never renames a base fire;
 *   - CRLF parses the same as LF.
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
static char s_np[512];
void recomp_now_playing_publish(const char *artist, const char *title)
{ snprintf(s_np, sizeof s_np, "%s|%s", artist ? artist : "", title ? title : ""); }
void xbox_now_playing_notify_leaf(const char *leaf);
void xbox_now_playing_notify_custom(const char *path);

static char s_ct[512];   /* <root>/custom_tracks */

static void put(const char *rel, const char *text)
{
    char path[640];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", s_ct, rel);
    f = fopen(path, "wb");
    assert(f);
    fputs(text, f);
    fclose(f);
}

static void put_titles(const char *text) { put("titles.txt", text); }

static void fire(const char *leaf)
{
    char path[640];
    snprintf(path, sizeof path, "%s/%s", s_ct, leaf);
    xbox_now_playing_notify_custom(path);
}

static void expect(const char *want)
{
    if (strcmp(s_np, want)) {
        fprintf(stderr, "got \"%s\", want \"%s\"\n", s_np, want);
        assert(!"published name mismatch");
    }
}

static void fill(char *buf, int ch, int n)
{
    memset(buf, ch, (size_t)n);
    buf[n] = 0;
}

int main(int argc, char **argv)
{
    const char *tc;
    assert(argc == 3);
    tc = argv[1];
    snprintf(s_ct, sizeof s_ct, "%s/custom_tracks", argv[2]);
    {   char cmd[640];
        snprintf(cmd, sizeof cmd, "mkdir -p %s", s_ct);
        assert(system(cmd) == 0); }

    if (!strcmp(tc, "hit")) {
        put_titles("jsrf-titles 1\n"
                   "# Made by Encore Studio.\n"
                   "\n"
                   "[track]\n"
                   "file=midnight_run.adx\n"
                   "title=Midnight Run (City Mix)\n"
                   "artist=The Night Bus\n"
                   "sha256=0123456789abcdef\n"
                   "futurekey=whatever\n");
        fire("midnight_run.adx");
        expect("|Midnight Run (City Mix)");   /* artist ignored in v1 */
    } else if (!strcmp(tc, "fold_dup")) {
        put_titles("jsrf-titles 1\n"
                   "[track]\nfile=Song.adx\ntitle=First Title\n"
                   "[track]\nfile=song.ADX\ntitle=Second Title\n");
        fire("SONG.adx");
        expect("|First Title");
    } else if (!strcmp(tc, "miss")) {
        put_titles("jsrf-titles 1\n[track]\nfile=other.adx\ntitle=Other\n");
        fire("midnight_run.adx");
        expect("|midnight_run.adx");
    } else if (!strcmp(tc, "missing")) {
        fire("midnight_run.adx");
        expect("|midnight_run.adx");
    } else if (!strcmp(tc, "badversion")) {
        put_titles("jsrf-titles 2\n[track]\nfile=midnight_run.adx\ntitle=Nope\n");
        fire("midnight_run.adx");
        expect("|midnight_run.adx");
    } else if (!strcmp(tc, "garbage")) {
        put_titles("jsrf-titles 1\n"
                   "this line is neither a section nor a pair\n"
                   "[track]\nfile=midnight_run.adx\ntitle=Nope\n");
        fire("midnight_run.adx");
        expect("|midnight_run.adx");
    } else if (!strcmp(tc, "key_first")) {
        put_titles("jsrf-titles 1\n"
                   "file=stray.adx\n"
                   "[track]\nfile=midnight_run.adx\ntitle=Nope\n");
        fire("midnight_run.adx");
        expect("|midnight_run.adx");
    } else if (!strcmp(tc, "badentry")) {
        put_titles("jsrf-titles 1\n"
                   "[track]\nfile=aaa.adx\n"
                   "[track]\nfile=bbb.adx\ntitle=Bee Title\n");
        fire("aaa.adx");
        expect("|aaa.adx");          /* no title=: the entry is skipped */
        fire("bbb.adx");
        expect("|Bee Title");        /* the rest of the table resolves */
    } else if (!strcmp(tc, "longtitle")) {
        char big[256], ok[256], want[512], text[1200];
        fill(big, 'A', 192);
        fill(ok, 'B', 191);
        snprintf(text, sizeof text,
                 "jsrf-titles 1\n[track]\nfile=big.adx\ntitle=%s\n"
                 "[track]\nfile=ok.adx\ntitle=%s\n", big, ok);
        put_titles(text);
        fire("big.adx");
        expect("|big.adx");          /* 192 bytes: skipped, fallback */
        snprintf(want, sizeof want, "|%s", ok);
        fire("ok.adx");
        expect(want);                /* 191 bytes: resolves whole */
    } else if (!strcmp(tc, "bigfile")) {
        char path[640];
        FILE *f;
        int i;
        put_titles("jsrf-titles 1\n[track]\nfile=midnight_run.adx\ntitle=Nope\n");
        snprintf(path, sizeof path, "%s/titles.txt", s_ct);
        f = fopen(path, "ab");
        assert(f);
        for (i = 0; i < 20000; i++) fputs("# padding padding padding\n", f);
        fclose(f);
        fire("midnight_run.adx");
        expect("|midnight_run.adx");   /* over 256 KB: counts as absent */
    } else if (!strcmp(tc, "cap")) {
        char text[8192];
        int i, off = 0;
        off += snprintf(text + off, sizeof text - (size_t)off, "jsrf-titles 1\n");
        for (i = 0; i < 70; i++)
            off += snprintf(text + off, sizeof text - (size_t)off,
                            "[track]\nfile=leaf%02d.adx\ntitle=T%02d\n", i, i);
        put_titles(text);
        fire("leaf63.adx");
        expect("|T63");              /* the 64th entry still loads */
        fire("leaf64.adx");
        expect("|leaf64.adx");       /* the 65th is ignored */
    } else if (!strcmp(tc, "orphan")) {
        put_titles("jsrf-titles 1\n"
                   "[track]\nfile=deleted.adx\ntitle=Ghost\n"
                   "[track]\nfile=real.adx\ntitle=Real Title\n");
        fire("real.adx");
        expect("|Real Title");
    } else if (!strcmp(tc, "baseguard")) {
        put_titles("jsrf-titles 1\n[track]\nfile=concept.adx\ntitle=Hacked Name\n");
        fire("whatever.adx");        /* force the lazy load */
        expect("|whatever.adx");
        xbox_now_playing_notify_leaf("concept");
        expect("Hideki Naganuma|The Concept of Love");
    } else if (!strcmp(tc, "sidecar_order")) {
        put_titles("jsrf-titles 1\n[track]\nfile=named.adx\ntitle=Dictionary Title\n");
        put("named.txt", "Sidecar Title\nSidecar Artist\n");
        fire("named.adx");
        expect("Sidecar Artist|Sidecar Title");   /* the name file wins */
        put("named.txt", "Renamed\n");
        fire("named.adx");
        expect("|Renamed");          /* read again, no restart */
        put("named.txt", "\n");
        fire("named.adx");
        expect("|Dictionary Title");   /* an empty one names nothing */
        put("plain.txt", "Plain Title\nPlain Artist\n");
        fire("plain.adx");
        expect("Plain Artist|Plain Title");   /* a name file beats the fallback */
    } else if (!strcmp(tc, "folder_files")) {
        put_titles("jsrf-titles 1\n[track]\nfile=other.adx\ntitle=Other\n");
        put("README.txt", "Custom tracks for JSRF Encore\n");
        put("readme.txt", "Custom tracks for JSRF Encore\n");
        fire("titles.adx");
        expect("|titles.adx");
        fire("Readme.adx");
        expect("|Readme.adx");
    } else if (!strcmp(tc, "crlf")) {
        put_titles("jsrf-titles 1\r\n\r\n[track]\r\n"
                   "file=mix_song.adx\r\ntitle=CRLF Title\r\n");
        fire("mix_song.adx");
        expect("|CRLF Title");
    } else {
        fprintf(stderr, "unknown case %s\n", tc);
        return 1;
    }

    printf("track_titles %s: ok\n", tc);
    return 0;
}
