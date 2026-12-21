/* Host driver for the save_backup block extracted from
 * port/switch/jsrf_switch.c. Builds synthetic title folders and
 * checks copy fidelity, the unchanged skip, rotation across boots,
 * and the failure path. All fixtures are its own, in a temp dir. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>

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

static int count_boot_dirs(const char *root)
{
    DIR *d = opendir(root);
    struct dirent *e;
    int n = 0;
    if (!d) return 0;
    while ((e = readdir(d)) != NULL)
        if (!strncmp(e->d_name, "boot-", 5)) n++;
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
    char tmpl[] = "/tmp/save-backup-test-XXXXXX";
    char *base = mkdtemp(tmpl);
    char p[1024], report[320];
    int rc, i;
    unsigned char save_v1[2048], save_v2[2048];

    if (!base) { perror("mkdtemp"); return 2; }
    for (i = 0; i < 2048; i++) { save_v1[i] = (unsigned char)(i * 7 + 1); save_v2[i] = (unsigned char)(i * 13 + 5); }

    /* --- scenario 0: empty title folder -> nothing to do --- */
    rc = save_backup_run(base, "20261218-115959", 5, report, sizeof report);
    CHECK(rc == 0, "empty set returns 0");
    snprintf(p, sizeof p, "%s/save-backups", base);
    CHECK(!exists(p), "empty set creates no save-backups folder");

    /* --- fixture: a played-in title folder, with decoys --- */
    snprintf(p, sizeof p, "%s/options.txt", base);
    put(p, (const unsigned char *)"log=1\nsave_backups=1\n", 21);
    snprintf(p, sizeof p, "%s/settings", base);
    put(p, (const unsigned char *)"scale=1\n", 8);
    snprintf(p, sizeof p, "%s/game/UDATA/4d53000a/save1.dat", base);
    put(p, save_v1, sizeof save_v1);
    snprintf(p, sizeof p, "%s/game/UDATA/4d53000a/save2.dat", base);
    put(p, (const unsigned char *)"second save", 11);
    snprintf(p, sizeof p, "%s/save/TitleData/title.dat", base);
    put(p, (const unsigned char *)"title data", 10);
    snprintf(p, sizeof p, "%s/save/UserData/user.dat", base);
    put(p, (const unsigned char *)"user data", 9);
    /* decoys: none of these may be copied */
    snprintf(p, sizeof p, "%s/save/Cache/junk.bin", base);
    put(p, (const unsigned char *)"cache", 5);
    snprintf(p, sizeof p, "%s/save/Partition0.img", base);
    put(p, (const unsigned char *)"partition", 9);
    snprintf(p, sizeof p, "%s/game/Media/movie.bin", base);
    put(p, (const unsigned char *)"media", 5);

    /* --- boot 1: a backup is made, byte-exact, decoys excluded --- */
    rc = save_backup_run(base, "20261218-120000", 5, report, sizeof report);
    printf("boot1: rc=%d report=%s\n", rc, report);
    CHECK(rc == 1, "first boot makes a backup");
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120000", base);
    CHECK(is_dir(p), "backup folder exists");
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120000/game/UDATA/4d53000a/save1.dat", base);
    { char q[1024]; snprintf(q, sizeof q, "%s/game/UDATA/4d53000a/save1.dat", base);
      CHECK(files_equal(p, q), "save1.dat copied byte-exact"); }
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120000/options.txt", base);
    { char q[1024]; snprintf(q, sizeof q, "%s/options.txt", base);
      CHECK(files_equal(p, q), "options.txt copied byte-exact"); }
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120000/save/UserData/user.dat", base);
    CHECK(exists(p), "UserData copied");
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120000/manifest.txt", base);
    CHECK(exists(p), "manifest written");
    snprintf(p, sizeof p, "%s/save-backups/HOW-TO-RESTORE.txt", base);
    CHECK(exists(p), "restore how-to written");
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120000/save/Cache/junk.bin", base);
    CHECK(!exists(p), "Cache decoy not copied");
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120000/save/Partition0.img", base);
    CHECK(!exists(p), "partition image decoy not copied");
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120000/game/Media/movie.bin", base);
    CHECK(!exists(p), "game Media decoy not copied");

    /* --- boot 2: unchanged set -> skipped, no new folder --- */
    rc = save_backup_run(base, "20261218-120001", 5, report, sizeof report);
    printf("boot2: rc=%d report=%s\n", rc, report);
    CHECK(rc == 0, "unchanged set is skipped");
    snprintf(p, sizeof p, "%s/save-backups", base);
    CHECK(count_boot_dirs(p) == 1, "still exactly one backup");

    /* --- boot 3: a changed save -> new backup, old one intact --- */
    snprintf(p, sizeof p, "%s/game/UDATA/4d53000a/save1.dat", base);
    put(p, save_v2, sizeof save_v2);
    rc = save_backup_run(base, "20261218-120002", 5, report, sizeof report);
    printf("boot3: rc=%d report=%s\n", rc, report);
    CHECK(rc == 1, "changed set makes a new backup");
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120002/game/UDATA/4d53000a/save1.dat", base);
    { static unsigned char buf[4096]; long n = read_all(p, buf, sizeof buf);
      CHECK(n == 2048 && !memcmp(buf, save_v2, 2048), "new backup holds the new bytes"); }
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120000/game/UDATA/4d53000a/save1.dat", base);
    { static unsigned char buf[4096]; long n = read_all(p, buf, sizeof buf);
      CHECK(n == 2048 && !memcmp(buf, save_v1, 2048), "old backup still holds the old bytes"); }

    /* --- rotation: five more changed boots -> only the newest 5 stay --- */
    for (i = 3; i <= 7; i++) {
        char stamp[32];
        snprintf(p, sizeof p, "%s/game/UDATA/4d53000a/save1.dat", base);
        save_v2[0] = (unsigned char)(0xA0 + i);
        put(p, save_v2, sizeof save_v2);
        snprintf(stamp, sizeof stamp, "20261218-1200%02d", i);
        rc = save_backup_run(base, stamp, 5, report, sizeof report);
        CHECK(rc == 1, "rotation boot makes a backup");
    }
    snprintf(p, sizeof p, "%s/save-backups", base);
    CHECK(count_boot_dirs(p) == 5, "rotation keeps exactly 5 backups");
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120000", base);
    CHECK(!exists(p), "oldest backup rotated out");
    snprintf(p, sizeof p, "%s/save-backups/boot-20261218-120007", base);
    CHECK(is_dir(p), "newest backup kept");

    /* --- failure path: save-backups blocked by a regular file --- */
    {
        char rootp[1024], blockp[1024];
        snprintf(rootp, sizeof rootp, "%s/save-backups", base);
        /* rotate everything out of the way under a scratch name first */
        snprintf(blockp, sizeof blockp, "%s/save-backups.real", base);
        CHECK(rename(rootp, blockp) == 0, "fixture: move real backups aside");
        put(rootp, (const unsigned char *)"not a folder", 12);
        snprintf(p, sizeof p, "%s/game/UDATA/4d53000a/save1.dat", base);
        save_v2[0] = 0xEE;
        put(p, save_v2, sizeof save_v2);
        rc = save_backup_run(base, "20261218-120010", 5, report, sizeof report);
        printf("blocked: rc=%d report=%s\n", rc, report);
        CHECK(rc == -1, "blocked destination reports failure, does not crash");
        /* the game folder itself is untouched and the boot would go on */
        snprintf(p, sizeof p, "%s/game/UDATA/4d53000a/save1.dat", base);
        { static unsigned char buf[4096]; long n = read_all(p, buf, sizeof buf);
          CHECK(n == 2048 && buf[0] == 0xEE, "source save untouched by the failure"); }
        remove(rootp);
        CHECK(rename(blockp, rootp) == 0, "fixture: restore real backups");
        rc = save_backup_run(base, "20261218-120011", 5, report, sizeof report);
        printf("recovered: rc=%d report=%s\n", rc, report);
        CHECK(rc == 1, "next boot backs up again after the failure");
    }

    printf("save_backup host test: %d checks, %d failure(s)\n", checks, failures);
    return failures ? 1 : 0;
}
