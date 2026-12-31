/* Host driver for the Android save_backup block (port/save_backup.h).
 * Builds synthetic app folders and checks copy fidelity, the
 * unchanged skip, the same-stamp collision, rotation across launches
 * with the setup screen's folders left alone, and the failure path.
 * Review 3 adds: a symlink inside a rotated-out backup is unlinked,
 * never followed (row 1096); a backup folder that will not delete
 * stops the rotation after one pass instead of looping at every
 * start; and a backup written with the clock behind the older
 * stamps is never pruned by its own run.
 * Game code pass 31 adds the collect side of the link rule: a
 * symlink inside the save tree itself is neither followed nor
 * collected, so only the real save files reach the backup.
 * All fixtures are its own, in a temp dir. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>

#include "../../port/save_backup.h"

static int failures, checks;

#define CHECK(cond, msg) do { \
    checks++; \
    if (!(cond)) { failures++; printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); } \
} while (0)

static void mk(const char *path)
{
    char tmp[1024];
    size_t i;
    snprintf(tmp, sizeof tmp, "%s", path);
    for (i = 1; tmp[i]; i++)
        if (tmp[i] == '/') { tmp[i] = 0; mkdir(tmp, 0755); tmp[i] = '/'; }
    mkdir(tmp, 0755);
}

static void put(const char *path, const unsigned char *data, size_t len)
{
    char tmp[1024];
    char *slash;
    FILE *f;
    snprintf(tmp, sizeof tmp, "%s", path);
    slash = strrchr(tmp, '/');
    if (slash) { *slash = 0; mk(tmp); }
    f = fopen(path, "wb");
    if (!f) { perror(path); exit(2); }
    if (len && fwrite(data, 1, len, f) != len) { perror("fwrite"); exit(2); }
    fclose(f);
}

static long read_all(const char *path, unsigned char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f) return -1;
    n = fread(buf, 1, cap, f);
    fclose(f);
    return (long)n;
}

static int exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static int is_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* Counts the folders of one family in a save-backups folder:
 * "-launch" matches the plain and the -2, -3... collision forms
 * (the marker sits mid-name there); "-setup" is a plain suffix. */
static int count_family(const char *root, const char *marker)
{
    DIR *d = opendir(root);
    struct dirent *e;
    int n = 0;
    if (!d) return 0;
    while ((e = readdir(d)) != NULL) {
        char full[1024];
        size_t nl = strlen(e->d_name), ml = strlen(marker);
        int hit = !strcmp(marker, "-setup")
            ? (nl > ml && !strcmp(e->d_name + nl - ml, marker))
            : (strstr(e->d_name, marker) != NULL);
        if (!hit) continue;
        snprintf(full, sizeof full, "%s/%s", root, e->d_name);
        if (is_dir(full)) n++;
    }
    closedir(d);
    return n;
}

static int files_equal(const char *a, const char *b)
{
    static unsigned char ba[65536], bb[65536];
    long na = read_all(a, ba, sizeof ba);
    long nb = read_all(b, bb, sizeof bb);
    return na >= 0 && na == nb && !memcmp(ba, bb, (size_t)na);
}

int main(void)
{
    char tmpl[] = "/tmp/save-backup-android-test-XXXXXX";
    char *base = mkdtemp(tmpl);
    char p[1024], report[320];
    int rc, i;
    unsigned char save_v1[2048], save_v2[2048];

    if (!base) { perror("mkdtemp"); return 2; }
    for (i = 0; i < 2048; i++) { save_v1[i] = (unsigned char)(i * 7 + 1); save_v2[i] = (unsigned char)(i * 13 + 5); }

    /* --- scenario 0: empty app folder -> nothing to do --- */
    rc = save_backup_run(base, "20261223-115959", 5, report, sizeof report);
    CHECK(rc == 0, "empty set returns 0");
    snprintf(p, sizeof p, "%s/save-backups", base);
    CHECK(!exists(p), "empty set creates no save-backups folder");

    /* --- fixture: a played-in app folder, with decoys --- */
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/85BE4CFBC301/save.dat", base);
    put(p, save_v1, sizeof save_v1);
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/85BE4CFBC301/SaveMeta.xbx", base);
    put(p, (const unsigned char *)"meta one", 8);
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/85BE4CFBC302/save.dat", base);
    put(p, (const unsigned char *)"second save", 11);
    snprintf(p, sizeof p, "%s/mods/graffiti-import/done/tag-one.egt", base);
    put(p, (const unsigned char *)"tag one bytes", 13);
    snprintf(p, sizeof p, "%s/mods/graffiti-import/done/tag-two.egt", base);
    put(p, (const unsigned char *)"tag two bytes", 13);
    /* decoys: none of these may be copied */
    snprintf(p, sizeof p, "%s/game/UDATA/4d53000a/other.dat", base);
    put(p, (const unsigned char *)"another title", 13);
    snprintf(p, sizeof p, "%s/game/Media/movie.bin", base);
    put(p, (const unsigned char *)"media", 5);
    snprintf(p, sizeof p, "%s/mods/graffiti-import/inbox.egt", base);
    put(p, (const unsigned char *)"not imported yet", 16);
    snprintf(p, sizeof p, "%s/save/UserData/user.dat", base);
    put(p, (const unsigned char *)"emulator tree", 13);
    snprintf(p, sizeof p, "%s/options.txt", base);
    put(p, (const unsigned char *)"save_backups=1\n", 15);
    snprintf(p, sizeof p, "%s/settings", base);
    put(p, (const unsigned char *)"scale=2\n", 8);

    /* --- launch 1: a backup is made, byte-exact, decoys excluded --- */
    rc = save_backup_run(base, "20261223-120000", 5, report, sizeof report);
    printf("launch1: rc=%d report=%s\n", rc, report);
    CHECK(rc == 1, "first launch makes a backup");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch", base);
    CHECK(is_dir(p), "backup folder exists with the launch name");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch/game/UDATA/5345000a/85BE4CFBC301/save.dat", base);
    { char q[1024]; snprintf(q, sizeof q, "%s/game/UDATA/5345000a/85BE4CFBC301/save.dat", base);
      CHECK(files_equal(p, q), "save.dat copied byte-exact"); }
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch/mods/graffiti-import/done/tag-one.egt", base);
    CHECK(exists(p), "imported tag copied");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch/manifest.txt", base);
    CHECK(exists(p), "manifest written");
    snprintf(p, sizeof p, "%s/save-backups/HOW-TO-RESTORE.txt", base);
    CHECK(exists(p), "restore how-to written");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch/game/UDATA/4d53000a/other.dat", base);
    CHECK(!exists(p), "another title's UDATA folder not copied");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch/game/Media/movie.bin", base);
    CHECK(!exists(p), "game Media decoy not copied");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch/mods/graffiti-import/inbox.egt", base);
    CHECK(!exists(p), "unimported inbox tag not copied");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch/save/UserData/user.dat", base);
    CHECK(!exists(p), "emulator save tree not copied");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch/options.txt", base);
    CHECK(!exists(p), "options.txt not in the Android set");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch/settings", base);
    CHECK(!exists(p), "settings not in the Android set");

    /* --- launch 2: unchanged set -> skipped, no new folder --- */
    rc = save_backup_run(base, "20261223-120001", 5, report, sizeof report);
    printf("launch2: rc=%d report=%s\n", rc, report);
    CHECK(rc == 0, "unchanged set is skipped");
    snprintf(p, sizeof p, "%s/save-backups", base);
    CHECK(count_family(p, "-launch") == 1, "still exactly one launch backup");

    /* --- launch 3: a changed save -> new backup, old one intact --- */
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/85BE4CFBC301/save.dat", base);
    put(p, save_v2, sizeof save_v2);
    rc = save_backup_run(base, "20261223-120002", 5, report, sizeof report);
    printf("launch3: rc=%d report=%s\n", rc, report);
    CHECK(rc == 1, "changed set makes a new backup");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120002-launch/game/UDATA/5345000a/85BE4CFBC301/save.dat", base);
    { static unsigned char buf[4096]; long n = read_all(p, buf, sizeof buf);
      CHECK(n == 2048 && !memcmp(buf, save_v2, 2048), "new backup holds the new bytes"); }
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch/game/UDATA/5345000a/85BE4CFBC301/save.dat", base);
    { static unsigned char buf[4096]; long n = read_all(p, buf, sizeof buf);
      CHECK(n == 2048 && !memcmp(buf, save_v1, 2048), "old backup still holds the old bytes"); }

    /* --- same stamp again, changed set -> the -2 collision form --- */
    snprintf(p, sizeof p, "%s/mods/graffiti-import/done/tag-one.egt", base);
    put(p, (const unsigned char *)"tag one changed", 15);
    rc = save_backup_run(base, "20261223-120002", 5, report, sizeof report);
    printf("collision: rc=%d report=%s\n", rc, report);
    CHECK(rc == 1, "same-stamp changed launch makes a backup");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120002-launch-2", base);
    CHECK(is_dir(p), "collision folder takes the -2 form");
    snprintf(p, sizeof p, "%s/save-backups", base);
    CHECK(count_family(p, "-launch") == 3, "collision folder counts in the family");

    /* --- rotation: the setup family is present and must survive ---
     * Two setup folders with a marker each, then changed launches
     * until more than five launch backups have been made: exactly
     * five launch folders stay, the oldest launch folders go, the
     * setup folders and their markers are untouched. */
    snprintf(p, sizeof p, "%s/save-backups/20261223-110000-setup/marker.txt", base);
    put(p, (const unsigned char *)"setup one", 9);
    snprintf(p, sizeof p, "%s/save-backups/20261223-110001-setup/marker.txt", base);
    put(p, (const unsigned char *)"setup two", 9);
    for (i = 3; i <= 7; i++) {
        char stamp[32];
        snprintf(p, sizeof p, "%s/game/UDATA/5345000a/85BE4CFBC301/save.dat", base);
        save_v2[0] = (unsigned char)(0xA0 + i);
        put(p, save_v2, sizeof save_v2);
        snprintf(stamp, sizeof stamp, "20261223-1200%02d", i);
        rc = save_backup_run(base, stamp, 5, report, sizeof report);
        CHECK(rc == 1, "rotation launch makes a backup");
    }
    snprintf(p, sizeof p, "%s/save-backups", base);
    CHECK(count_family(p, "-launch") == 5,
          "rotation keeps exactly 5 launch backups");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch", base);
    CHECK(!exists(p), "oldest launch backup rotated out");
    snprintf(p, sizeof p, "%s/save-backups/20261223-120007-launch", base);
    CHECK(is_dir(p), "newest launch backup kept");
    snprintf(p, sizeof p, "%s/save-backups/20261223-110000-setup/marker.txt", base);
    CHECK(exists(p), "first setup backup untouched by rotation");
    snprintf(p, sizeof p, "%s/save-backups/20261223-110001-setup/marker.txt", base);
    CHECK(exists(p), "second setup backup untouched by rotation");
    snprintf(p, sizeof p, "%s/save-backups", base);
    CHECK(count_family(p, "-setup") == 2, "both setup backups still counted");

    /* --- failure path: save-backups blocked by a regular file --- */
    {
        char rootp[1024], blockp[1024];
        snprintf(rootp, sizeof rootp, "%s/save-backups", base);
        snprintf(blockp, sizeof blockp, "%s/save-backups.real", base);
        CHECK(rename(rootp, blockp) == 0, "fixture: move real backups aside");
        put(rootp, (const unsigned char *)"not a folder", 12);
        snprintf(p, sizeof p, "%s/game/UDATA/5345000a/85BE4CFBC301/save.dat", base);
        save_v2[0] = 0xEE;
        put(p, save_v2, sizeof save_v2);
        rc = save_backup_run(base, "20261223-120010", 5, report, sizeof report);
        printf("blocked: rc=%d report=%s\n", rc, report);
        CHECK(rc == -1, "blocked destination reports failure, does not crash");
        snprintf(p, sizeof p, "%s/game/UDATA/5345000a/85BE4CFBC301/save.dat", base);
        { static unsigned char buf[4096]; long n = read_all(p, buf, sizeof buf);
          CHECK(n == 2048 && buf[0] == 0xEE, "source save untouched by the failure"); }
        remove(rootp);
        CHECK(rename(blockp, rootp) == 0, "fixture: restore real backups");
        rc = save_backup_run(base, "20261223-120011", 5, report, sizeof report);
        printf("recovered: rc=%d report=%s\n", rc, report);
        CHECK(rc == 1, "next launch backs up again after the failure");
    }

    /* --- Review 3 / row 1096: a symlink inside a rotated-out
     * backup is unlinked itself; the folder it points at keeps
     * every byte. (With stat in sb_remove_tree the walk followed
     * the link and deleted the target's contents.) --- */
    {
        char tmpl2[] = "/tmp/save-backup-link-test-XXXXXX";
        char *base2 = mkdtemp(tmpl2);
        char outside[1024];
        CHECK(base2 != NULL, "link: fixture dir made");
        snprintf(p, sizeof p, "%s/game/UDATA/5345000a/85BE4CFBC301/save.dat", base2);
        put(p, save_v1, sizeof save_v1);
        snprintf(outside, sizeof outside, "%s-outside", base2);
        snprintf(p, sizeof p, "%s/precious.txt", outside);
        put(p, (const unsigned char *)"do not delete", 13);
        for (i = 0; i < 6; i++) {
            char stamp[32];
            snprintf(stamp, sizeof stamp, "20261223-12000%d", i);
            snprintf(p, sizeof p, "%s/save-backups/%s-launch/marker.txt", base2, stamp);
            put(p, (const unsigned char *)"planted", 7);
        }
        snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch/linked", base2);
        CHECK(symlink(outside, p) == 0, "link: fixture link made");
        rc = save_backup_run(base2, "20261223-120100", 5, report, sizeof report);
        CHECK(rc == 1, "link: launch makes its backup");
        snprintf(p, sizeof p, "%s/save-backups", base2);
        CHECK(count_family(p, "-launch") == 5, "link: rotation still prunes to 5");
        snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch", base2);
        CHECK(!exists(p), "link: the linked backup folder is gone");
        snprintf(p, sizeof p, "%s/precious.txt", outside);
        { static unsigned char buf[64]; long n = read_all(p, buf, sizeof buf);
          CHECK(n == 13 && !memcmp(buf, "do not delete", 13),
                "link: the link target's contents survive byte for byte"); }
    }

    /* --- Review 3 / row 1096: a backup folder that will not
     * delete stops the rotation after one pass. The run returns
     * (this test finishing at all is half the proof) with the
     * family unpruned. --- */
    {
        char tmpl3[] = "/tmp/save-backup-stuck-test-XXXXXX";
        char *base3 = mkdtemp(tmpl3);
        char locked[1024];
        CHECK(base3 != NULL, "stuck: fixture dir made");
        snprintf(p, sizeof p, "%s/game/UDATA/5345000a/85BE4CFBC301/save.dat", base3);
        put(p, save_v1, sizeof save_v1);
        for (i = 0; i < 6; i++) {
            char stamp[32];
            snprintf(stamp, sizeof stamp, "20261223-12000%d", i);
            snprintf(p, sizeof p, "%s/save-backups/%s-launch/marker.txt", base3, stamp);
            put(p, (const unsigned char *)"planted", 7);
        }
        snprintf(locked, sizeof locked,
                 "%s/save-backups/20261223-120000-launch/locked", base3);
        snprintf(p, sizeof p, "%s/precious.bin", locked);
        put(p, (const unsigned char *)"stuck", 5);
        CHECK(chmod(locked, 0500) == 0, "stuck: folder locked read-only");
        rc = save_backup_run(base3, "20261223-120100", 5, report, sizeof report);
        CHECK(rc == 1, "stuck: the launch backup itself is made");
        snprintf(p, sizeof p, "%s/save-backups", base3);
        CHECK(count_family(p, "-launch") == 7,
              "stuck: rotation stopped after the one failed pass");
        snprintf(p, sizeof p, "%s/precious.bin", locked);
        CHECK(exists(p), "stuck: the undeletable folder's contents stay");
        chmod(locked, 0755);
    }

    /* --- Review 3: a backup written with the clock behind the
     * older stamps sorts oldest of all; its own run must not
     * prune it. The next-oldest goes instead. --- */
    {
        char tmpl4[] = "/tmp/save-backup-skew-test-XXXXXX";
        char *base4 = mkdtemp(tmpl4);
        CHECK(base4 != NULL, "skew: fixture dir made");
        snprintf(p, sizeof p, "%s/game/UDATA/5345000a/85BE4CFBC301/save.dat", base4);
        put(p, save_v1, sizeof save_v1);
        for (i = 0; i < 5; i++) {
            char stamp[32];
            snprintf(stamp, sizeof stamp, "20261223-12000%d", i);
            snprintf(p, sizeof p, "%s/save-backups/%s-launch/marker.txt", base4, stamp);
            put(p, (const unsigned char *)"planted", 7);
        }
        rc = save_backup_run(base4, "20260101-000000", 5, report, sizeof report);
        CHECK(rc == 1, "skew: the skewed launch makes its backup");
        snprintf(p, sizeof p, "%s/save-backups/20260101-000000-launch", base4);
        CHECK(is_dir(p), "skew: the just-written backup survives its own run");
        snprintf(p, sizeof p, "%s/save-backups/20261223-120000-launch", base4);
        CHECK(!exists(p), "skew: the next-oldest was pruned instead");
        snprintf(p, sizeof p, "%s/save-backups/20261223-120004-launch", base4);
        CHECK(is_dir(p), "skew: the newest of the old family stays");
        snprintf(p, sizeof p, "%s/save-backups", base4);
        CHECK(count_family(p, "-launch") == 5, "skew: the family is still 5");
    }

    /* --- Game code pass 31: the collect walk does not follow
     * links out of the save set. A symlink planted in the save
     * tree pointing at an outside folder, and one pointing at an
     * outside file, are neither recursed into nor collected: only
     * the real save files are backed up. (The gc31 probe's fixture,
     * as a suite case.) --- */
    {
        char tmpl5[] = "/tmp/save-backup-collect-link-test-XXXXXX";
        char *base5 = mkdtemp(tmpl5);
        char outside5[1024];
        CHECK(base5 != NULL, "collect-link: fixture dir made");
        snprintf(p, sizeof p, "%s/game/UDATA/5345000a/JSRFDATA.SAV", base5);
        put(p, (const unsigned char *)"REAL-SAVE", 9);
        snprintf(outside5, sizeof outside5, "%s-outside", base5);
        snprintf(p, sizeof p, "%s/SECRET.txt", outside5);
        put(p, (const unsigned char *)"OUTSIDE-THE-SAVE-SET", 20);
        snprintf(p, sizeof p, "%s/game/UDATA/5345000a/escape", base5);
        CHECK(symlink(outside5, p) == 0, "collect-link: folder link made");
        snprintf(p, sizeof p, "%s/leaked.txt", outside5);
        put(p, (const unsigned char *)"leaked", 6);
        { char q[1024];
          snprintf(q, sizeof q, "%s/game/UDATA/5345000a/leaked-link.txt", base5);
          CHECK(symlink(p, q) == 0, "collect-link: file link made"); }
        rc = save_backup_run(base5, "20261227-090000", 5, report, sizeof report);
        printf("collect-link: rc=%d report=%s\n", rc, report);
        CHECK(rc == 1, "collect-link: launch makes its backup");
        CHECK(strstr(report, "1 file(s)") != NULL,
              "collect-link: only the one real save file is collected");
        snprintf(p, sizeof p, "%s/save-backups/20261227-090000-launch/game/UDATA/5345000a/JSRFDATA.SAV", base5);
        CHECK(exists(p), "collect-link: the real save is in the backup");
        snprintf(p, sizeof p, "%s/save-backups/20261227-090000-launch/game/UDATA/5345000a/escape/SECRET.txt", base5);
        CHECK(!exists(p), "collect-link: the outside file is not in the backup");
        snprintf(p, sizeof p, "%s/save-backups/20261227-090000-launch/game/UDATA/5345000a/leaked-link.txt", base5);
        CHECK(!exists(p), "collect-link: the file link is not in the backup");
        snprintf(p, sizeof p, "%s/SECRET.txt", outside5);
        CHECK(exists(p), "collect-link: the outside folder is untouched");
    }

    printf("save_backup_android host test: %d checks, %d failure(s)\n", checks, failures);
    return failures ? 1 : 0;
}
