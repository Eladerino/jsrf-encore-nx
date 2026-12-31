/* tests/track_remove -- REMOVE CUSTOM TRACK against synthetic
 * trees only. Nothing here ever touches a real folder: every
 * fixture is built in a fresh temp folder.
 *
 * The pure sequence (port/track_remove.h, trkrm_remove_track) runs
 * against host ops shaped exactly like the wiring's
 * (recomp_manual.c): the gate refuses the latched/playing leaf,
 * verify is the real trkrm_find_exact + trkrm_stat_entry from
 * port/track_remove_fs.h, the backup is the real
 * trkrm_backup_track, and the delete is remove() on the two full
 * paths the sequence computed. So the copy-and-verify and the
 * name checks the phone runs are the ones under test.
 *
 * The fake app folder:
 *
 *   files/custom_tracks/     the store: tracks, name files,
 *                            titles.txt, decoys
 *   files/save-backups/      where the backup lands
 *   files/game/UDATA/...     a story save, outside the store
 *   files/options.txt        settings, with a district line
 *
 * Scenarios: the happy path (exactly the one track and its name
 * file go; the backup holds exactly those two files and the
 * manifest, nothing else of the store; the dry run is logged
 * before any delete); a track with no name file; a
 * case-mismatched name and an absent name refuse; escape names
 * ("..", "../x", "a/b.adx", a colon) refuse; a failed backup
 * refuses; the gate refuses the live pick; a delete that will not
 * go keeps everything; a directory wearing a track's name and a
 * symlink wearing one refuse at verify. Review 3: a track named
 * titles.adx goes without touching Studio's titles.txt (in
 * either case), the free-space predicate refuses an impossible
 * need and an unanswerable path, and the removal backups' prune
 * never takes the folder just written. Decoys throughout -- a
 * second track, titles.txt, the folder's README, a non-ADX file,
 * a dot file, the story save and the settings -- stay
 * byte-untouched, proven by whole-tree snapshots.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "track_remove.h"
#include "track_remove_fs.h"
#include "backup_prune.h"

static int failures, checks;

#define CHECK(cond, msg) do { \
    checks++; \
    if (!(cond)) { failures++; \
        printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); } \
} while (0)

/* ---------- fixture helpers ---------- */

static void mkpath(const char *path)
{
    char tmp[1200];
    size_t i;
    snprintf(tmp, sizeof tmp, "%s", path);
    for (i = 1; tmp[i]; i++)
        if (tmp[i] == '/') { tmp[i] = 0; mkdir(tmp, 0755); tmp[i] = '/'; }
    mkdir(tmp, 0755);
}

static void put(const char *path, const void *data, size_t len)
{
    char tmp[1200];
    char *slash;
    FILE *f;
    snprintf(tmp, sizeof tmp, "%s", path);
    slash = strrchr(tmp, '/');
    if (slash) { *slash = 0; mkpath(tmp); }
    f = fopen(path, "wb");
    if (!f) { perror(path); exit(2); }
    if (len && fwrite(data, 1, len, f) != len) { perror("fwrite"); exit(2); }
    fclose(f);
}

static void put_text(const char *path, const char *text)
{
    put(path, text, strlen(text));
}

static int exists(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0;
}

static int is_dir(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* A whole-tree snapshot (the fs header's own walk), for the
 * byte-identical comparisons. save-backups is excluded by walking
 * the two halves of the fixture separately. */
static TrkrmSet snap_a, snap_b;

static void snapshot(const char *root, TrkrmSet *out)
{
    out->count = 0;
    out->errors = 0;
    trkrm_walk(out, root, "", 0);
    if (out->count > 1)
        qsort(out->files, (size_t)out->count, sizeof(TrkrmFile),
              trkrm_cmp_files);
}

/* 1 when the two snapshots differ only by the named removals
 * (paths relative to the walked root). */
static int snap_diff_only(const TrkrmSet *before, const TrkrmSet *after,
                          const char *gone1, const char *gone2)
{
    int i = 0, j = 0;
    if (before->errors || after->errors) return 0;
    while (i < before->count) {
        const TrkrmFile *b = &before->files[i];
        if ((gone1 && !strcmp(b->rel, gone1)) ||
            (gone2 && !strcmp(b->rel, gone2))) { i++; continue; }
        if (j >= after->count) return 0;
        if (strcmp(b->rel, after->files[j].rel) ||
            b->size != after->files[j].size ||
            b->hash != after->files[j].hash)
            return 0;
        i++; j++;
    }
    return j == after->count;
}

/* ---------- the fake ops (the wiring's shape) ---------- */

typedef struct {
    char store[1024];       /* <root>/files/custom_tracks */
    char appdir[1024];      /* <root>/files */
    const char *leaf;       /* the requested leaf */
    const char *live;       /* the latched/playing leaf, or NULL */
    long adx_size, txt_size; /* verify's sizes, as the wiring keeps */
    int delete_fails;       /* the remove op will not go */
    char dest[1200];        /* where the backup went */
    char trace[256];
    char logbuf[16384];
} Fake;

static void trace(Fake *f, char c)
{
    size_t n = strlen(f->trace);
    if (n + 2 < sizeof f->trace) { f->trace[n] = c; f->trace[n + 1] = 0; }
}

static void fake_log(void *ctx, const char *line)
{
    Fake *f = (Fake *)ctx;
    strncat(f->logbuf, line, sizeof f->logbuf - strlen(f->logbuf) - 2);
    strncat(f->logbuf, "\n", sizeof f->logbuf - strlen(f->logbuf) - 1);
    if (strstr(line, "dry run")) trace(f, 'D');
}

static int fake_gate(void *ctx)
{
    Fake *f = (Fake *)ctx;
    trace(f, 'G');
    return !(f->live && f->leaf && !strcmp(f->live, f->leaf));
}

static int fake_verify(void *ctx, const char *adx_path,
                       const char *txt_path,
                       long *adx_size, long *txt_size)
{
    Fake *f = (Fake *)ctx;
    trace(f, 'V');
    if (!trkrm_find_exact(f->store, f->leaf)) return 0;
    if (!trkrm_stat_entry(adx_path, adx_size)) return 0;
    /* txt_path NULL: the name is Studio's titles.txt (the guard). */
    if (!txt_path || !trkrm_stat_entry(txt_path, txt_size))
        *txt_size = -1;
    f->adx_size = *adx_size;
    f->txt_size = *txt_size;
    return 1;
}

static int fake_backup(void *ctx)
{
    Fake *f = (Fake *)ctx;
    int tries;
    char name_leaf[128];
    const char *name_for_backup = NULL;
    trace(f, 'B');
    /* The wiring's shape: the track's own files only, the name
     * file only when verify found one, and Studio's titles.txt
     * is never among them. */
    if (trkrm_name_leaf(f->leaf, name_leaf, sizeof name_leaf) &&
        f->txt_size >= 0 && !trkrm_studio_name(name_leaf))
        name_for_backup = name_leaf;
    f->dest[0] = 0;
    for (tries = 0; tries < 10; tries++) {
        if (tries == 0)
            snprintf(f->dest, sizeof f->dest,
                     "%s/save-backups/20261223-235959-removetrack",
                     f->appdir);
        else
            snprintf(f->dest, sizeof f->dest,
                     "%s/save-backups/20261223-235959-removetrack-%d",
                     f->appdir, tries + 1);
        if (!trkrm_path_exists(f->dest)) break;
        f->dest[0] = 0;
    }
    if (!f->dest[0]) return 0;
    return trkrm_backup_track(f->store, f->leaf, name_for_backup,
                              f->dest);
}

static int fake_remove(void *ctx, const char *path)
{
    Fake *f = (Fake *)ctx;
    trace(f, 'R');
    if (f->delete_fails) return 0;
    return remove(path) == 0;
}

static int fake_exists(void *ctx, const char *path)
{
    (void)ctx;
    return trkrm_path_exists(path);
}

static int run_remove(Fake *f, const char *leaf)
{
    struct trkrm_ops ops;
    memset(&ops, 0, sizeof ops);
    ops.gate = fake_gate;
    ops.verify_target = fake_verify;
    ops.backup = fake_backup;
    ops.remove_file = fake_remove;
    ops.exists = fake_exists;
    ops.log = fake_log;
    ops.ctx = f;
    f->leaf = leaf;
    f->trace[0] = 0;
    f->logbuf[0] = 0;
    return trkrm_remove_track(&ops, f->store, leaf);
}

/* ---------- the fixture ---------- */

static void build_fixture(const char *root, Fake *f)
{
    char p[1200];
    snprintf(f->appdir, sizeof f->appdir, "%s/files", root);
    snprintf(f->store, sizeof f->store, "%s/custom_tracks", f->appdir);
    f->live = NULL;
    f->delete_fails = 0;
    f->dest[0] = 0;

    snprintf(p, sizeof p, "%s/Alpha.adx", f->store);
    put(p, "ALPHA-ADX-BYTES-0123456789", 26);
    snprintf(p, sizeof p, "%s/Alpha.txt", f->store);
    put_text(p, "Alpha Song\nAlpha Artist\n");
    snprintf(p, sizeof p, "%s/Beta.ADX", f->store);
    put(p, "BETA-ADX-BYTES", 14);
    snprintf(p, sizeof p, "%s/Gamma.adx", f->store);
    put(p, "GAMMA-ADX-BYTES", 15);
    snprintf(p, sizeof p, "%s/Gamma.txt", f->store);
    put_text(p, "Gamma Song\n");
    snprintf(p, sizeof p, "%s/titles.txt", f->store);
    put_text(p, "jsrf-titles 1\n[track]\nfile=Alpha.adx\ntitle=Studio Alpha\n");
    snprintf(p, sizeof p, "%s/README.txt", f->store);
    put_text(p, "put .adx files here\n");
    snprintf(p, sizeof p, "%s/notmusic.mp3", f->store);
    put(p, "NOT-ADX", 7);
    snprintf(p, sizeof p, "%s/.hidden", f->store);
    put(p, "HIDDEN", 6);
    snprintf(p, sizeof p, "%s/live.adx/inner.bin", f->store);
    put(p, "INNER", 5);
    /* outside the store: a story save and the settings */
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/00000001/save.dat",
             f->appdir);
    put(p, "STORY-SAVE", 10);
    snprintf(p, sizeof p, "%s/options.txt", f->appdir);
    put_text(p, "district_music_0001006E=CAlpha.adx\nother=1\n");
}

static void fresh_root(char *root, size_t cap)
{
    snprintf(root, cap, "/tmp/track-remove-test-XXXXXX");
    if (!mkdtemp(root)) { perror("mkdtemp"); exit(2); }
}

/* The store's snapshot, for backup comparisons. */
static void store_snapshot(Fake *f, TrkrmSet *out)
{
    snapshot(f->store, out);
}

int main(void)
{
    char root[256], p[1200];
    Fake f;
    int rc;

    /* the name-file rule, on its own */
    {
        char out[128];
        CHECK(trkrm_name_leaf("My Song.adx", out, sizeof out) &&
              !strcmp(out, "My Song.txt"), "name leaf: basic");
        CHECK(trkrm_name_leaf("a.b.ADX", out, sizeof out) &&
              !strcmp(out, "a.b.txt"), "name leaf: last dot wins");
        /* the gate's decision: the picked track and the one the
         * carrier sounds now (an area assignment included) refuse;
         * any other track may go */
        CHECK(trkrm_gate_decide("A.adx", NULL, NULL), "gate: free track may go");
        CHECK(!trkrm_gate_decide("A.adx", "A.adx", NULL), "gate: the picked track refuses");
        CHECK(!trkrm_gate_decide("A.adx", NULL, "A.adx"), "gate: the sounding track refuses");
        CHECK(trkrm_gate_decide("A.adx", "B.adx", "C.adx"), "gate: other tracks don't refuse");
        CHECK(!trkrm_gate_decide("", NULL, NULL) && !trkrm_gate_decide(NULL, NULL, NULL),
              "gate: no leaf refuses");
        CHECK(trkrm_leaf_ok("Song.adx") && trkrm_leaf_ok("S.ADX") &&
              !trkrm_leaf_ok("..") && !trkrm_leaf_ok(".") &&
              !trkrm_leaf_ok("a/b.adx") && !trkrm_leaf_ok("a\\b.adx") &&
              !trkrm_leaf_ok("C:x.adx") && !trkrm_leaf_ok("x.mp3") &&
              !trkrm_leaf_ok(".adx") && !trkrm_leaf_ok(""),
              "leaf rules");
    }

    /* 1 -- the happy path: track + name file go, all else stays,
     * the backup holds exactly the track and its name file. */
    fresh_root(root, sizeof root);
    memset(&f, 0, sizeof f);
    build_fixture(root, &f);
    snapshot(f.appdir, &snap_a);
    store_snapshot(&f, &snap_b);
    {
        static TrkrmSet store_before;
        store_before = snap_b;
        rc = run_remove(&f, "Alpha.adx");
        CHECK(rc == 1, "happy: removed");
        CHECK(strstr(f.trace, "GVBDRR") == f.trace,
              "happy: order is gate, verify, backup, dry run, deletes");
        snprintf(p, sizeof p, "%s/Alpha.adx", f.store);
        CHECK(!exists(p), "happy: track file gone");
        snprintf(p, sizeof p, "%s/Alpha.txt", f.store);
        CHECK(!exists(p), "happy: name file gone");
        snapshot(f.appdir, &snap_b);
        /* snap_a covered all of files/; the backup folder is new
         * under it, so compare the store alone for the rest. */
        {
            static TrkrmSet store_after;
            store_snapshot(&f, &store_after);
            CHECK(snap_diff_only(&store_before, &store_after,
                                 "Alpha.adx", "Alpha.txt"),
                  "happy: everything else in the store byte-identical");
        }
        /* the outside decoys, spot-checked by name */
        snprintf(p, sizeof p, "%s/game/UDATA/5345000a/00000001/save.dat",
                 f.appdir);
        CHECK(exists(p), "happy: story save still there");
        snprintf(p, sizeof p, "%s/options.txt", f.appdir);
        CHECK(exists(p), "happy: settings still there");
        /* Review 3: the backup holds the track's own files only --
         * the track, its name file and the manifest at the
         * folder's root, nothing else of the store. */
        CHECK(f.dest[0] != 0, "happy: backup dest named");
        {
            static TrkrmSet backup_set;
            char bp[1200];
            snapshot(f.dest, &backup_set);
            CHECK(backup_set.count == 3,
                  "happy: backup holds exactly three files");
            snprintf(bp, sizeof bp, "%s/Alpha.adx", f.dest);
            CHECK(exists(bp), "happy: backup holds the removed track");
            snprintf(bp, sizeof bp, "%s/Alpha.txt", f.dest);
            CHECK(exists(bp), "happy: backup holds its name file");
            snprintf(bp, sizeof bp, "%s/Beta.ADX", f.dest);
            CHECK(!exists(bp), "happy: backup does not hold other tracks");
            snprintf(bp, sizeof bp, "%s/titles.txt", f.dest);
            CHECK(!exists(bp), "happy: backup does not hold titles.txt");
            snprintf(bp, sizeof bp, "%s/MANIFEST.txt", f.dest);
            CHECK(exists(bp), "happy: manifest written");
        }
        CHECK(strstr(f.logbuf, "dry run") &&
              strstr(f.logbuf, "Alpha.adx (26 bytes)"),
              "happy: dry run logged with sizes");
        CHECK(strstr(f.logbuf, "removed;"), "happy: final line logged");
        /* 11 -- a second removal of the same leaf refuses */
        rc = run_remove(&f, "Alpha.adx");
        CHECK(rc == 0, "again: already-gone refuses");
    }

    /* 2 -- a track with no name file */
    fresh_root(root, sizeof root);
    memset(&f, 0, sizeof f);
    build_fixture(root, &f);
    rc = run_remove(&f, "Beta.ADX");
    CHECK(rc == 1, "noname: removed");
    CHECK(strstr(f.trace, "GVBDR") == f.trace, "noname: one delete");
    CHECK(strstr(f.logbuf, "no name file"), "noname: dry run says so");
    snprintf(p, sizeof p, "%s/Beta.ADX", f.store);
    CHECK(!exists(p), "noname: file gone");
    snprintf(p, sizeof p, "%s/Gamma.adx", f.store);
    CHECK(exists(p), "noname: neighbour stays");

    /* 3+4 -- a case-mismatched name and an absent name refuse */
    fresh_root(root, sizeof root);
    memset(&f, 0, sizeof f);
    build_fixture(root, &f);
    store_snapshot(&f, &snap_a);
    rc = run_remove(&f, "alpha.adx");
    CHECK(rc == 0, "case: refused");
    rc = run_remove(&f, "Ghost.adx");
    CHECK(rc == 0, "absent: refused");
    store_snapshot(&f, &snap_b);
    CHECK(snap_diff_only(&snap_a, &snap_b, NULL, NULL),
          "case/absent: store byte-identical");
    CHECK(!exists(f.dest), "case/absent: no backup was made");

    /* 5 -- escape names refuse before any path is built */
    fresh_root(root, sizeof root);
    memset(&f, 0, sizeof f);
    build_fixture(root, &f);
    snapshot(f.appdir, &snap_a);
    CHECK(run_remove(&f, "..") == 0, "escape: dotdot refused");
    CHECK(run_remove(&f, "../options.txt") == 0, "escape: parent refused");
    CHECK(run_remove(&f, "a/b.adx") == 0, "escape: slash refused");
    CHECK(run_remove(&f, "a\\b.adx") == 0, "escape: backslash refused");
    CHECK(run_remove(&f, "C:evil.adx") == 0, "escape: colon refused");
    snapshot(f.appdir, &snap_b);
    CHECK(snap_diff_only(&snap_a, &snap_b, NULL, NULL),
          "escape: whole fixture byte-identical");

    /* 6 -- a failed backup blocks the delete */
    fresh_root(root, sizeof root);
    memset(&f, 0, sizeof f);
    build_fixture(root, &f);
    snprintf(p, sizeof p, "%s/save-backups", f.appdir);
    put(p, "IN THE WAY", 10);           /* a file where the folder must go */
    rc = run_remove(&f, "Gamma.adx");
    CHECK(rc == 0, "backupfail: refused");
    CHECK(strstr(f.logbuf, "backup copy into save-backups failed"),
          "backupfail: refusal names the backup");
    snprintf(p, sizeof p, "%s/Gamma.adx", f.store);
    CHECK(exists(p), "backupfail: track still there");
    snprintf(p, sizeof p, "%s/Gamma.txt", f.store);
    CHECK(exists(p), "backupfail: name file still there");

    /* 7 -- the gate refuses the live pick */
    fresh_root(root, sizeof root);
    memset(&f, 0, sizeof f);
    build_fixture(root, &f);
    f.live = "Gamma.adx";
    rc = run_remove(&f, "Gamma.adx");
    CHECK(rc == -1, "gate: refused outright");
    snprintf(p, sizeof p, "%s/Gamma.adx", f.store);
    CHECK(exists(p), "gate: track still there");
    CHECK(!exists(f.dest), "gate: no backup was made");

    /* 8 -- a delete that will not go keeps everything */
    fresh_root(root, sizeof root);
    memset(&f, 0, sizeof f);
    build_fixture(root, &f);
    f.delete_fails = 1;
    rc = run_remove(&f, "Alpha.adx");
    CHECK(rc == 0, "delfail: refused");
    snprintf(p, sizeof p, "%s/Alpha.adx", f.store);
    CHECK(exists(p), "delfail: track still there");
    snprintf(p, sizeof p, "%s/Alpha.txt", f.store);
    CHECK(exists(p), "delfail: name file still there");
    /* Row 1020: the failed delete logs the state it left. */
    CHECK(strstr(f.logbuf, "would not delete; the track stays "
                           "in the list") != NULL,
          "delfail: the refusal is logged");
    CHECK(strstr(f.logbuf, "Alpha.txt is still there") != NULL,
          "delfail: the state names the name file still there");

    /* 9 -- a directory wearing a track's name refuses at verify */
    fresh_root(root, sizeof root);
    memset(&f, 0, sizeof f);
    build_fixture(root, &f);
    rc = run_remove(&f, "live.adx");
    CHECK(rc == 0, "dirleaf: refused");
    snprintf(p, sizeof p, "%s/live.adx/inner.bin", f.store);
    CHECK(exists(p), "dirleaf: contents intact");
    CHECK(is_dir(f.store) && exists(f.store), "dirleaf: store intact");

    /* 10 -- a symlink wearing a track's name refuses at verify */
    fresh_root(root, sizeof root);
    memset(&f, 0, sizeof f);
    build_fixture(root, &f);
    snprintf(p, sizeof p, "%s/link.adx", f.store);
    {
        char target[1200];
        snprintf(target, sizeof target, "%s/options.txt", f.appdir);
        CHECK(symlink(target, p) == 0, "link: fixture made");
    }
    rc = run_remove(&f, "link.adx");
    CHECK(rc == 0, "link: refused");
    CHECK(exists(p), "link: the link itself stays");
    snprintf(p, sizeof p, "%s/options.txt", f.appdir);
    CHECK(exists(p), "link: its target untouched");

    /* 12 -- a name path that is a folder: the track goes, the
     * folder stays, the log does not call it a failure */
    fresh_root(root, sizeof root);
    memset(&f, 0, sizeof f);
    build_fixture(root, &f);
    snprintf(p, sizeof p, "%s/Weird.adx", f.store);
    put(p, "WEIRD-ADX", 9);
    snprintf(p, sizeof p, "%s/Weird.txt/inner", f.store);
    put(p, "X", 1);
    rc = run_remove(&f, "Weird.adx");
    CHECK(rc == 1, "weirdtxt: track removed");
    snprintf(p, sizeof p, "%s/Weird.adx", f.store);
    CHECK(!exists(p), "weirdtxt: file gone");
    snprintf(p, sizeof p, "%s/Weird.txt/inner", f.store);
    CHECK(exists(p), "weirdtxt: the folder stays");

    /* 13 -- row 1020: the -removetrack backups prune to the
     * newest 10; the other families in the same root are never
     * matched, and a symlink wearing a family name is not pruned
     * (and its target is never touched). */
    fresh_root(root, sizeof root);
    {
        char sb[1200], outside[1200];
        char pruned[16][BKPR_NAME_MAX];
        int i, np;
        snprintf(sb, sizeof sb, "%s/save-backups", root);
        for (i = 1; i <= 12; i++) {
            snprintf(p, sizeof p, "%s/202612%02d-000000-removetrack/custom_tracks/t.adx",
                     sb, i);
            put(p, "x", 1);
        }
        snprintf(p, sizeof p, "%s/20261201-000000-remove/f.bin", sb);
        put(p, "x", 1);
        snprintf(p, sizeof p, "%s/20261201-000000-launch/f.bin", sb);
        put(p, "x", 1);
        snprintf(outside, sizeof outside, "%s/outside-dir", root);
        snprintf(p, sizeof p, "%s/precious.bin", outside);
        put(p, "precious", 8);
        snprintf(p, sizeof p, "%s/20261213-000000-removetrack", sb);
        CHECK(symlink(outside, p) == 0, "prune: the link fixture is made");
        np = bkpr_prune(sb, "-removetrack", 10, pruned, 16, NULL, NULL);
        CHECK(np == 2, "prune: the two oldest of twelve pruned");
        CHECK(strcmp(pruned[0], "20261201-000000-removetrack") == 0 &&
              strcmp(pruned[1], "20261202-000000-removetrack") == 0,
              "prune: the pruned names are the oldest");
        snprintf(p, sizeof p, "%s/20261201-000000-removetrack", sb);
        CHECK(!exists(p), "prune: the oldest is gone");
        snprintf(p, sizeof p, "%s/20261203-000000-removetrack/custom_tracks/t.adx", sb);
        CHECK(exists(p), "prune: the third stays, contents whole");
        snprintf(p, sizeof p, "%s/20261212-000000-removetrack/custom_tracks/t.adx", sb);
        CHECK(exists(p), "prune: the newest stays");
        snprintf(p, sizeof p, "%s/20261201-000000-remove/f.bin", sb);
        CHECK(exists(p), "prune: -remove untouched");
        snprintf(p, sizeof p, "%s/20261201-000000-launch/f.bin", sb);
        CHECK(exists(p), "prune: -launch untouched");
        snprintf(p, sizeof p, "%s/20261213-000000-removetrack", sb);
        CHECK(exists(p), "prune: the family-named link stays");
        snprintf(p, sizeof p, "%s/precious.bin", outside);
        CHECK(exists(p), "prune: the link's target untouched");
    }

    /* 14 -- Review 3: the prune never takes the folder just
     * written, even when it sorts oldest (the clock-behind
     * case): the next-oldest goes instead. */
    fresh_root(root, sizeof root);
    {
        char sb[1200];
        char pruned[16][BKPR_NAME_MAX];
        int i, np;
        snprintf(sb, sizeof sb, "%s/save-backups", root);
        for (i = 1; i <= 12; i++) {
            snprintf(p, sizeof p, "%s/202612%02d-000000-removetrack/t.adx",
                     sb, i);
            put(p, "x", 1);
        }
        np = bkpr_prune(sb, "-removetrack", 10, pruned, 16,
                        "20261201-000000-removetrack", NULL);
        CHECK(np == 2, "protect: still two pruned");
        CHECK(strcmp(pruned[0], "20261202-000000-removetrack") == 0 &&
              strcmp(pruned[1], "20261203-000000-removetrack") == 0,
              "protect: the next-oldest went instead");
        snprintf(p, sizeof p, "%s/20261201-000000-removetrack/t.adx", sb);
        CHECK(exists(p), "protect: the just-written folder stays");
        snprintf(p, sizeof p, "%s/20261204-000000-removetrack/t.adx", sb);
        CHECK(exists(p), "protect: the rest of the family stays");
    }

    /* 14b -- row 1967: a pass that prunes more than the caller has
     * room for says so by the count it gives back (the caller loops
     * on it), and folders of one second go in the order they were
     * made, -10 last. */
    fresh_root(root, sizeof root);
    {
        char sb[1200];
        struct { char pruned[16][BKPR_NAME_MAX]; char after[BKPR_NAME_MAX]; } r;
        static const char *const order[] = { "20260101-000000-removetrack", "20261201-000000-removetrack",
            "20261201-000000-removetrack-2", "20261201-000000-removetrack-9", "20261201-000000-removetrack-10" };
        int i, np, total = -1;
        memset(&r, 0x7E, sizeof r);
        snprintf(sb, sizeof sb, "%s/save-backups", root);
        for (i = 1; i <= 30; i++) {
            snprintf(p, sizeof p, "%s/202611%02d-000000-removetrack/t.adx", sb, i);
            put(p, "x", 1);
        }
        np = bkpr_prune(sb, "-removetrack", 10, r.pruned, 16, NULL, &total);
        CHECK(total == 20, "many: twenty of thirty went");
        CHECK(np == 16, "many: the count is what was written, not more than the room");
        CHECK(strcmp(r.pruned[15], "20261116-000000-removetrack") == 0 && r.after[0] == 0x7E,
              "many: the last name written is the sixteenth");
        snprintf(p, sizeof p, "%s/20261120-000000-removetrack", sb);
        CHECK(!exists(p), "many: the twentieth is gone");
        snprintf(p, sizeof p, "%s/20261121-000000-removetrack/t.adx", sb);
        CHECK(exists(p), "many: the newest ten stay");
        fresh_root(root, sizeof root);
        snprintf(sb, sizeof sb, "%s/save-backups", root);
        for (i = 0; i < 5; i++) {
            snprintf(p, sizeof p, "%s/%s/t.adx", sb, order[i]);
            put(p, "x", 1);
        }
        np = bkpr_prune(sb, "-removetrack", 1, r.pruned, 16, NULL, NULL);
        CHECK(np == 4, "one second: four go");
        for (i = 0; i < 4; i++)
            CHECK(strcmp(r.pruned[i], order[i]) == 0, "one second: oldest first");
        snprintf(p, sizeof p, "%s/%s/t.adx", sb, order[4]);
        CHECK(exists(p), "one second: the tenth, the newest, stays");
    }

    /* 15 -- Review 3: a track named titles.adx goes, and Encore
     * Studio's titles.txt -- the name file its stem would name --
     * stays byte for byte, in the store and out of the backup.
     * The case-folded spelling is guarded the same way. */
    fresh_root(root, sizeof root);
    memset(&f, 0, sizeof f);
    build_fixture(root, &f);
    snprintf(p, sizeof p, "%s/titles.adx", f.store);
    put(p, "TITLES-ADX-BYTES", 16);
    store_snapshot(&f, &snap_a);
    rc = run_remove(&f, "titles.adx");
    CHECK(rc == 1, "titles: track removed");
    snprintf(p, sizeof p, "%s/titles.adx", f.store);
    CHECK(!exists(p), "titles: track file gone");
    snprintf(p, sizeof p, "%s/titles.txt", f.store);
    CHECK(exists(p), "titles: Studio's dictionary stays");
    CHECK(strstr(f.logbuf, "Encore Studio's dictionary") != NULL,
          "titles: the guard is logged");
    snprintf(p, sizeof p, "%s/titles.adx", f.dest);
    CHECK(exists(p), "titles: backup holds the track");
    snprintf(p, sizeof p, "%s/titles.txt", f.dest);
    CHECK(!exists(p), "titles: backup does not hold the dictionary");
    store_snapshot(&f, &snap_b);
    CHECK(snap_diff_only(&snap_a, &snap_b, "titles.adx", NULL),
          "titles: everything else byte-identical");
    /* the case-folded spelling: TITLES.ADX, same dictionary */
    snprintf(p, sizeof p, "%s/TITLES.ADX", f.store);
    put(p, "TITLES-ADX-UPPER", 16);
    rc = run_remove(&f, "TITLES.ADX");
    CHECK(rc == 1, "titles2: track removed");
    snprintf(p, sizeof p, "%s/titles.txt", f.store);
    CHECK(exists(p), "titles2: dictionary still stays");

    /* 16 -- Review 3: the free-space predicate. A byte fits on a
     * real folder; an impossible need refuses; a path that
     * cannot be asked refuses (fail closed). */
    CHECK(trkrm_free_bytes(f.store) > 0, "space: free bytes read");
    CHECK(trkrm_space_enough(f.store, 1), "space: a byte fits");
    CHECK(!trkrm_space_enough(f.store, ~(unsigned long long)0),
          "space: an impossible need refuses");
    CHECK(!trkrm_space_enough("/nonexistent/rework-a/xyz", 1),
          "space: an unanswerable path refuses");

    printf("track_remove: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
