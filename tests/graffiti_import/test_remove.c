/* tests/graffiti_import -- the REMOVE IMPORTED TAG redo (S3, row 968)
 * against synthetic trees only. Nothing here ever touches a real
 * save: every fixture is built in a fresh temp folder.
 *
 * The pure sequence (port/graffiti_import.h, grfi_remove_tag) runs
 * against host ops that work a fake app folder shaped like the real
 * one:
 *
 *   files/graffiti_ledger.txt                  the import ledger
 *   files/game/UDATA/5345000a/<folder>/        one save per folder:
 *       save.dat, SaveMeta.xbx (name line inside)
 *   files/mods/graffiti-import/done/           the imported sources
 *   files/save-backups/<stamp>-remove/         where backups land
 *
 * The delete op mimics the wiring's grfi_partial_remove shape over
 * host paths: save.dat, then SaveMeta.xbx, then the folder, each by
 * its full path. The backup op is the real grfir_backup_tree from
 * port/grfi_remove_fs.h, so the copy-and-verify the phone runs is
 * the copy-and-verify under test.
 *
 * Scenarios: the happy path (exactly the one tag goes, slots
 * restored, ledger drops it, backup verified first); a SaveMeta
 * name mismatch refuses; a failed backup refuses; the builder-busy
 * gate refuses; a failed delete keeps the ledger entry; ledger
 * folders that are dot handles or paths refuse. Decoys throughout:
 * a second imported tag, an editor-made GRAFFITI003 that is in no
 * ledger, a story save, settings files, and the done/ sources.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "graffiti_import.h"
#include "grfi_remove_fs.h"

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
    return stat(path, &st) == 0;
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

static int files_equal(const char *a, const char *b)
{
    static unsigned char ba[65536], bb[65536];
    long na = read_all(a, ba, sizeof ba);
    long nb = read_all(b, bb, sizeof bb);
    return na >= 0 && na == nb && !memcmp(ba, bb, (size_t)na);
}

/* ---------- the fake ops ---------- */

static char g_root[1024];           /* the fake app folder ("files") */
static int g_gate_open;             /* the builder-idle gate */
static int g_delete_fails;          /* simulate a delete that won't go */
static int g_custom[2][4][5];
static int g_value[2][4][5];
static char g_trace[2048];          /* op order, one letter per op */
static char g_log[8192];            /* every [GRFI] line, in order */
static int g_dryrun_before_delete;

static void trace(char c)
{
    size_t n = strlen(g_trace);
    if (n + 2 < sizeof g_trace) { g_trace[n] = c; g_trace[n + 1] = 0; }
}

static void fake_log(void *ctx, const char *line)
{
    (void)ctx;
    strncat(g_log, line, sizeof g_log - strlen(g_log) - 2);
    strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
    if (strstr(line, "dry run")) trace('D');
}

static int fake_gate(void *ctx)
{
    (void)ctx;
    trace('G');
    return g_gate_open;
}

static int fake_custom(void *ctx, int page, int row, int column)
{
    (void)ctx;
    return g_custom[page][row][column];
}

static int fake_value(void *ctx, int page, int row, int column)
{
    (void)ctx;
    return g_value[page][row][column];
}

static void fake_restore(void *ctx, int page, int row, int column,
                         int stock)
{
    (void)ctx;
    trace('R');
    g_value[page][row][column] = stock;
}

static void fake_clear(void *ctx, int page, int row, int column)
{
    (void)ctx;
    g_custom[page][row][column] = 0;
}

/* "U:\<folder>\<file>" -> the fake tree's host path. */
static void host_of(char *out, size_t cap, const char *xbox_path)
{
    char rel[512];
    size_t i;
    snprintf(rel, sizeof rel, "%s", xbox_path + 3);   /* skip U:\ */
    for (i = 0; rel[i]; i++)
        if (rel[i] == '\\') rel[i] = '/';
    snprintf(out, cap, "%s/game/UDATA/5345000a/%s", g_root, rel);
}

static int fake_verify(void *ctx, const char *folder,
                       const char *want_name)
{
    char xp[160], hp[1200], name[64];
    uint8_t buf[512];
    size_t len = 0;
    (void)ctx;
    trace('V');
    snprintf(xp, sizeof xp, "U:\\%s\\SaveMeta.xbx", folder);
    host_of(hp, sizeof hp, xp);
    if (!grfir_read_file(hp, buf, sizeof buf, &len)) return 0;
    if (!grfi_savemeta_name(buf, len, name, sizeof name)) return 0;
    return strcmp(name, want_name) == 0;
}

static int fake_backup(void *ctx, const char *folder)
{
    char udata[1200], ledger[1200], dest[1200];
    (void)ctx;
    trace('B');
    snprintf(udata, sizeof udata, "%s/game/UDATA/5345000a", g_root);
    snprintf(ledger, sizeof ledger, "%s/graffiti_ledger.txt", g_root);
    snprintf(dest, sizeof dest, "%s/save-backups/20261223-000000-remove",
             g_root);
    return grfir_backup_tree(udata, ledger, dest, folder);
}

static long fake_size(void *ctx, const char *xbox_path)
{
    char hp[1200];
    long sz;
    (void)ctx;
    host_of(hp, sizeof hp, xbox_path);
    if (!grfir_file_size(hp, &sz)) return -1;
    return sz;
}

static int fake_delete(void *ctx, const char *folder)
{
    char hp[1200];
    int gone = 0;
    (void)ctx;
    trace('X');
    if (strstr(g_log, "dry run")) g_dryrun_before_delete = 1;
    if (g_delete_fails) return 0;
    snprintf(hp, sizeof hp, "%s/game/UDATA/5345000a/%s/save.dat",
             g_root, folder);
    gone += remove(hp) == 0;
    snprintf(hp, sizeof hp, "%s/game/UDATA/5345000a/%s/SaveMeta.xbx",
             g_root, folder);
    gone += remove(hp) == 0;
    snprintf(hp, sizeof hp, "%s/game/UDATA/5345000a/%s", g_root, folder);
    gone += rmdir(hp) == 0;
    return gone == 3;
}

static const struct grfi_remove_ops fake_ops = {
    fake_gate, fake_custom, fake_value, fake_restore, fake_clear,
    fake_verify, fake_backup, fake_size, fake_delete, fake_log, NULL
};

/* ---------- the fixture ---------- */

#define HASH_A "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define HASH_B "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define HASH_C "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"

static unsigned char save_a[3000], save_b[1500];

static void build_tree(void)
{
    char p[1200];
    int i;
    for (i = 0; i < 3000; i++) save_a[i] = (unsigned char)(i * 7 + 3);
    for (i = 0; i < 1500; i++) save_b[i] = (unsigned char)(i * 11 + 5);

    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI001/save.dat",
             g_root);
    put(p, save_a, sizeof save_a);
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI001/SaveMeta.xbx",
             g_root);
    put_text(p, "GRAFFITI001\n");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI002/save.dat",
             g_root);
    put(p, save_b, sizeof save_b);
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI002/SaveMeta.xbx",
             g_root);
    put_text(p, "GRAFFITI002\n");
    /* decoys: an editor-made tag in no ledger, a story save, the
     * title's own files, the done/ sources, settings */
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI003/save.dat",
             g_root);
    put_text(p, "editor made");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI003/SaveMeta.xbx",
             g_root);
    put_text(p, "GRAFFITI003\n");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/PLAYER1/save.dat",
             g_root);
    put_text(p, "story progress");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/TitleMeta.xbx", g_root);
    put_text(p, "title meta");
    snprintf(p, sizeof p, "%s/mods/graffiti-import/done/tag-a.egt",
             g_root);
    put_text(p, "container a");
    snprintf(p, sizeof p, "%s/mods/graffiti-import/done/tag-b.egt",
             g_root);
    put_text(p, "container b");
    snprintf(p, sizeof p, "%s/options.txt", g_root);
    put_text(p, "grfi_remove=0\n");
    snprintf(p, sizeof p, "%s/graffiti_ledger.txt", g_root);
    {
        FILE *f = fopen(p, "w");
        if (!f) { perror(p); exit(2); }
        fprintf(f, "%s 0 GRAFFITI001\n", HASH_A);
        fprintf(f, "%s 1 GRAFFITI002\n", HASH_B);
        fclose(f);
    }
    /* slots: tag 0 in use in two cells (one per page); a custom cell
     * holding tag 1; a NON-custom cell holding value 0, which the
     * clearing must leave alone */
    memset(g_custom, 0, sizeof g_custom);
    memset(g_value, 0, sizeof g_value);
    g_custom[0][1][2] = 1; g_value[0][1][2] = 0;
    g_custom[1][3][4] = 1; g_value[1][3][4] = 0;
    g_custom[0][0][0] = 1; g_value[0][0][0] = 1;
    g_custom[0][2][1] = 0; g_value[0][2][1] = 0;
}

static void reset_run_state(void)
{
    g_gate_open = 1;
    g_delete_fails = 0;
    g_trace[0] = 0;
    g_log[0] = 0;
    g_dryrun_before_delete = 0;
}

static void fresh_root(const char *tag)
{
    char tmpl[256];
    snprintf(tmpl, sizeof tmpl, "/tmp/grfi-remove-%s-XXXXXX", tag);
    {
        char *r = mkdtemp(tmpl);
        if (!r) { perror("mkdtemp"); exit(2); }
        snprintf(g_root, sizeof g_root, "%s/files", r);
    }
    mkpath(g_root);
    build_tree();
    reset_run_state();
}

static int ledger_has(const char *hash)
{
    char p[1200];
    snprintf(p, sizeof p, "%s/graffiti_ledger.txt", g_root);
    return grfi_ledger_contains(p, hash);
}

static int ledger_count(void)
{
    char p[1200];
    snprintf(p, sizeof p, "%s/graffiti_ledger.txt", g_root);
    return grfi_ledger_count(p);
}

static void stock_table(int stock[4][5])
{
    int r, c;
    for (r = 0; r < 4; r++)
        for (c = 0; c < 5; c++)
            stock[r][c] = 100 + r * 5 + c;
}

/* ---------- scenarios ---------- */

static void test_units(void)
{
    char name[64];
    static const uint8_t u16[] = {
        'G',0,'R',0,'A',0,'F',0,'F',0,'I',0,'T',0,'I',0,
        '0',0,'0',0,'2',0,'\n',0
    };
    static const uint8_t u16bom[] = {
        0xFF,0xFE,'G',0,'R',0,'A',0,'F',0,'F',0,'I',0,'T',0,
        'I',0,'0',0,'0',0,'3',0
    };
    static const uint8_t junk[] = { 0x01, 0x02, 0x03, 0x04 };

    CHECK(grfi_savemeta_name((const uint8_t *)"GRAFFITI001\n", 12,
                             name, sizeof name) &&
          strcmp(name, "GRAFFITI001") == 0, "savemeta: plain name line");
    CHECK(grfi_savemeta_name(u16, sizeof u16, name, sizeof name) &&
          strcmp(name, "GRAFFITI002") == 0, "savemeta: UTF-16LE");
    CHECK(grfi_savemeta_name(u16bom, sizeof u16bom, name,
                             sizeof name) &&
          strcmp(name, "GRAFFITI003") == 0, "savemeta: UTF-16LE BOM");
    CHECK(!grfi_savemeta_name(junk, sizeof junk, name, sizeof name),
          "savemeta: binary junk refused");
    CHECK(!grfi_savemeta_name((const uint8_t *)"", 0, name,
                              sizeof name),
          "savemeta: empty refused");
    CHECK(grfi_remove_folder_ok("GRAFFITI001"), "folder: GRAFFITInnn ok");
    CHECK(grfi_remove_folder_ok("85BE4CFBC301"), "folder: hashed ok");
    CHECK(!grfi_remove_folder_ok(".."), "folder: dotdot refused");
    CHECK(!grfi_remove_folder_ok("."), "folder: dot refused");
    CHECK(!grfi_remove_folder_ok(".hidden"), "folder: leading dot refused");
    CHECK(!grfi_remove_folder_ok("a/b"), "folder: slash refused");
    CHECK(!grfi_remove_folder_ok("a\\b"), "folder: backslash refused");
    CHECK(!grfi_remove_folder_ok(""), "folder: empty refused");
    CHECK(!grfi_remove_folder_ok(NULL), "folder: NULL refused");
    grfi_tag_name(0, name, sizeof name);
    CHECK(strcmp(name, "GRAFFITI001") == 0, "tag name: slot 0");
    grfi_tag_name(41, name, sizeof name);
    CHECK(strcmp(name, "GRAFFITI042") == 0, "tag name: slot 41");
}

static void test_happy(void)
{
    int stock[4][5];
    char p[1200];
    int rc;
    fresh_root("happy");
    stock_table(stock);
    rc = grfi_remove_tag(&fake_ops, stock, 0, "GRAFFITI001",
                         (snprintf(p, sizeof p, "%s/graffiti_ledger.txt",
                                   g_root), p), HASH_A);
    CHECK(rc == 1, "happy: removal lands");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI001", g_root);
    CHECK(!exists(p), "happy: the tag's folder is gone");
    CHECK(!ledger_has(HASH_A), "happy: ledger drops the tag");
    CHECK(ledger_has(HASH_B) && ledger_count() == 1,
          "happy: the other tag stays listed");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI002/save.dat",
             g_root);
    {
        static unsigned char buf[65536];
        CHECK(read_all(p, buf, sizeof buf) == 1500 &&
              !memcmp(buf, save_b, sizeof save_b),
              "happy: second tag present, byte-exact");
    }
    {
        char q[1200];
        snprintf(q, sizeof q,
                 "%s/save-backups/20261223-000000-remove/UDATA/"
                 "GRAFFITI002/save.dat", g_root);
        CHECK(files_equal(p, q), "happy: backup holds tag two byte-exact");
        snprintf(q, sizeof q,
                 "%s/save-backups/20261223-000000-remove/UDATA/"
                 "GRAFFITI001/save.dat", g_root);
        CHECK(exists(q), "happy: backup holds the removed tag's save");
        snprintf(q, sizeof q,
                 "%s/save-backups/20261223-000000-remove/UDATA/"
                 "GRAFFITI001/SaveMeta.xbx", g_root);
        CHECK(exists(q), "happy: backup holds its SaveMeta");
        snprintf(q, sizeof q,
                 "%s/save-backups/20261223-000000-remove/MANIFEST.txt",
                 g_root);
        CHECK(exists(q), "happy: backup manifest written");
        snprintf(q, sizeof q,
                 "%s/save-backups/20261223-000000-remove/"
                 "graffiti_ledger.txt", g_root);
        CHECK(exists(q), "happy: backup holds the ledger as it was");
    }
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI003/save.dat",
             g_root);
    CHECK(exists(p), "happy: editor-made decoy untouched");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/PLAYER1/save.dat",
             g_root);
    CHECK(exists(p), "happy: story save untouched");
    snprintf(p, sizeof p, "%s/mods/graffiti-import/done/tag-a.egt",
             g_root);
    CHECK(exists(p), "happy: done/ source untouched");
    CHECK(g_value[0][1][2] == stock[1][2] && !g_custom[0][1][2],
          "happy: slot page 0 restored to stock and cleared");
    CHECK(g_value[1][3][4] == stock[3][4] && !g_custom[1][3][4],
          "happy: slot page 1 restored to stock and cleared");
    CHECK(g_value[0][0][0] == 1 && g_custom[0][0][0],
          "happy: the other tag's cell left alone");
    CHECK(g_value[0][2][1] == 0 && !g_custom[0][2][1],
          "happy: non-custom cell holding the value left alone");
    CHECK(g_dryrun_before_delete, "happy: dry run logged before delete");
    CHECK(strstr(g_log, "U:\\GRAFFITI001\\save.dat (3000 bytes)") != NULL,
          "happy: dry run names save.dat with its size");
    CHECK(strstr(g_log, "U:\\GRAFFITI001\\SaveMeta.xbx (12 bytes)") != NULL,
          "happy: dry run names SaveMeta with its size");
    {
        const char *g = strchr(g_trace, 'G'), *v = strchr(g_trace, 'V'),
                   *b = strchr(g_trace, 'B'), *x = strchr(g_trace, 'X');
        CHECK(g && v && b && x && g < v && v < b && b < x,
              "happy: order is gate, verify, backup, delete");
    }
}

static void test_mismatch(void)
{
    int stock[4][5];
    char p[1200];
    int rc;
    fresh_root("mismatch");
    stock_table(stock);
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI002/SaveMeta.xbx",
             g_root);
    put_text(p, "GRAFFITI999\n");
    snprintf(p, sizeof p, "%s/graffiti_ledger.txt", g_root);
    rc = grfi_remove_tag(&fake_ops, stock, 1, "GRAFFITI002", p, HASH_B);
    CHECK(rc == 0, "mismatch: refused");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI002/save.dat",
             g_root);
    CHECK(exists(p), "mismatch: the save is untouched");
    CHECK(ledger_has(HASH_B), "mismatch: ledger entry kept");
    snprintf(p, sizeof p, "%s/save-backups", g_root);
    CHECK(!exists(p), "mismatch: no backup was made");
    CHECK(strchr(g_trace, 'X') == NULL, "mismatch: delete never ran");
}

static void test_backup_fails(void)
{
    int stock[4][5];
    char p[1200];
    int rc;
    fresh_root("nobak");
    stock_table(stock);
    /* save-backups as a regular file: the backup cannot land */
    snprintf(p, sizeof p, "%s/save-backups", g_root);
    put_text(p, "blocked");
    snprintf(p, sizeof p, "%s/graffiti_ledger.txt", g_root);
    rc = grfi_remove_tag(&fake_ops, stock, 0, "GRAFFITI001", p, HASH_A);
    CHECK(rc == 0, "backup-fail: refused");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI001/save.dat",
             g_root);
    CHECK(exists(p), "backup-fail: the save is untouched");
    CHECK(ledger_has(HASH_A), "backup-fail: ledger entry kept");
    CHECK(strchr(g_trace, 'X') == NULL, "backup-fail: delete never ran");
}

static void test_gate_busy(void)
{
    int stock[4][5];
    char p[1200];
    int rc;
    fresh_root("busy");
    stock_table(stock);
    g_gate_open = 0;                /* the builder is running */
    snprintf(p, sizeof p, "%s/graffiti_ledger.txt", g_root);
    rc = grfi_remove_tag(&fake_ops, stock, 0, "GRAFFITI001", p, HASH_A);
    CHECK(rc == -1, "busy: gate refusal is -1");
    CHECK(strlen(g_trace) == 1, "busy: nothing ran but the gate");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI001/save.dat",
             g_root);
    CHECK(exists(p), "busy: the save is untouched");
    CHECK(ledger_has(HASH_A), "busy: ledger entry kept");
}

static void test_delete_fails(void)
{
    int stock[4][5];
    char p[1200];
    int rc;
    fresh_root("delfail");
    stock_table(stock);
    g_delete_fails = 1;
    snprintf(p, sizeof p, "%s/graffiti_ledger.txt", g_root);
    rc = grfi_remove_tag(&fake_ops, stock, 0, "GRAFFITI001", p, HASH_A);
    CHECK(rc == 0, "delete-fail: reported as not removed");
    CHECK(ledger_has(HASH_A), "delete-fail: ledger entry kept for retry");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI001/save.dat",
             g_root);
    CHECK(exists(p), "delete-fail: the save is untouched");
}

static void test_dot_traps(void)
{
    int stock[4][5];
    char p[1200];
    int rc;
    fresh_root("dots");
    stock_table(stock);
    snprintf(p, sizeof p, "%s/graffiti_ledger.txt", g_root);
    rc = grfi_remove_tag(&fake_ops, stock, 7, "..", p, HASH_C);
    CHECK(rc == 0, "dots: dotdot folder refused");
    rc = grfi_remove_tag(&fake_ops, stock, 7, "GRAFFITI001/../GRAFFITI002",
                         p, HASH_C);
    CHECK(rc == 0, "dots: traversal folder refused");
    rc = grfi_remove_tag(&fake_ops, stock, 7, ".", p, HASH_C);
    CHECK(rc == 0, "dots: dot folder refused");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI001/save.dat",
             g_root);
    CHECK(exists(p), "dots: first tag untouched");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/GRAFFITI002/save.dat",
             g_root);
    CHECK(exists(p), "dots: second tag untouched");
    snprintf(p, sizeof p, "%s/game/UDATA/5345000a/PLAYER1/save.dat",
             g_root);
    CHECK(exists(p), "dots: story save untouched");
    CHECK(strchr(g_trace, 'X') == NULL, "dots: delete never ran");
}

int main(void)
{
    test_units();
    test_happy();
    test_mismatch();
    test_backup_fails();
    test_gate_busy();
    test_delete_fails();
    test_dot_traps();
    printf("remove-tag checks: %d, failures: %d\n", checks, failures);
    return failures != 0;
}
