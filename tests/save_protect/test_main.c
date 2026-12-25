/* tests/save_protect: the pure decision table of port/save_protect.h.
 *
 * Every row is one HOST path, one arm state and one call kind, with
 * the action item 17 requires. Review 3 moved the match from the
 * guest U: name to the translated host path (a relative open through
 * a directory handle never spells the name), so the table is written
 * in host paths: the user-data folder (UserData / UDATA) plus the
 * JSRFDATA.SAV leaf is the story save, and nothing else is. The
 * kernel's file layer is not linked here: what is proven is that the
 * classification the layer consults sends exactly the story save --
 * and nothing else -- to the side file once a jump has armed
 * protection, and that the divert's seed copy plus the fixed
 * no-truncate open leave the side file holding the save's bytes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

#include "save_protect.h"

static int s_checks, s_failures;

static const char *action_name(enum SpAction a)
{
    switch (a) {
    case SP_PASS:        return "pass";
    case SP_KEEP_DELETE: return "keep-delete";
    case SP_DIVERT_WRITE: return "divert-write";
    case SP_READ_SIDE:   return "read-side";
    }
    return "?";
}

static void expect(const char *path, int armed, int wrote_side, int op,
                   enum SpAction want)
{
    enum SpAction got = sp_classify_host(path, armed, wrote_side, op);
    s_checks++;
    if (got != want) {
        s_failures++;
        printf("FAIL classify_host(%s, armed=%d, wrote=%d, op=%d): got %s, want %s\n",
               path ? path : "(null)", armed, wrote_side, op,
               action_name(got), action_name(want));
    } else {
        printf("ok: %s op=%d armed=%d wrote=%d -> %s\n",
               path ? path : "(null)", op, armed, wrote_side, action_name(got));
    }
}

static void expect_side_pred(const char *path, int want)
{
    int got = sp_is_story_save_side_host_path(path);
    s_checks++;
    if (got != want) {
        s_failures++;
        printf("FAIL side_pred(%s): got %d, want %d\n", path, got, want);
    } else {
        printf("ok: side_pred(%s) -> %d\n", path, got);
    }
}

static void expect_side(const char *real, const char *want)
{
    char buf[512];
    s_checks++;
    if (!sp_side_name(real, buf, sizeof buf) || strcmp(buf, want)) {
        s_failures++;
        printf("FAIL side_name(%s): got %s, want %s\n", real, buf, want);
    } else {
        printf("ok: side_name(%s) -> %s\n", real, buf);
    }
}

static void seed_fail(const char *msg)
{
    s_failures++;
    printf("FAIL seed: %s\n", msg);
}

static void write_all(const char *path, const char *bytes)
{
    FILE *f = fopen(path, "wb");
    if (!f) { seed_fail("cannot write the seed save"); return; }
    fwrite(bytes, 1, strlen(bytes), f);
    fclose(f);
}

static char *read_all(const char *path, char *buf, size_t n)
{
    FILE *f = fopen(path, "rb");
    size_t got;
    if (!f) return NULL;
    got = fread(buf, 1, n - 1, f);
    fclose(f);
    buf[got] = 0;
    return buf;
}

/* The divert's content behaviour (Review 3): the side file is seeded
 * with the real save and opened without truncating, so a read-write
 * open patches the save it expects instead of seeing an empty file. */
static void test_seed_and_divert(void)
{
    char dir[] = "/tmp/sp_seed_XXXXXX";
    char real[600], side[600], buf[600];
    const char *SAVE = "JSRF-SAVE-0123456789-abcdef-tail";
    int fd;
    if (!mkdtemp(dir)) { s_checks++; seed_fail("mkdtemp"); return; }
    snprintf(real, sizeof real, "%s/JSRFDATA.SAV", dir);
    if (!sp_side_name(real, side, sizeof side)) { s_checks++; seed_fail("side name"); return; }
    write_all(real, SAVE);

    /* The seed: the session's first diverted write copies the real
     * save into the side file before the side file is opened. */
    s_checks++;
    if (sp_copy_file(real, side) != 1)
        seed_fail("the seed copy failed");
    else if (!read_all(side, buf, sizeof buf) || strcmp(buf, SAVE) != 0)
        seed_fail("the side file does not hold the save after the seed");
    else
        printf("ok: seed: the side file holds the real save's bytes\n");

    /* The diverted open itself: O_RDWR | O_CREAT, no O_TRUNC -- the
     * flags the fixed kernel uses. A patch at offset 0 must leave
     * the save's tail standing (the old truncating open emptied the
     * file, so a read-write open saw an empty save). */
    s_checks++;
    fd = open(side, O_RDWR | O_CREAT, 0644);
    if (fd < 0) {
        seed_fail("the diverted open failed");
    } else {
        if (write(fd, "PATCH", 5) != 5)
            seed_fail("the patch write failed");
        close(fd);
        if (!read_all(side, buf, sizeof buf) || strncmp(buf, "PATCH", 5) != 0
            || strcmp(buf + 5, SAVE + 5) != 0)
            seed_fail("the side file's tail did not survive the diverted open");
        else
            printf("ok: seed: a diverted read-write open patches the head and keeps the tail\n");
    }

    /* The real save is never touched. */
    s_checks++;
    if (!read_all(real, buf, sizeof buf) || strcmp(buf, SAVE) != 0)
        seed_fail("the real save changed");
    else
        printf("ok: seed: the real save is unchanged\n");

    /* A missing source fails the copy and creates nothing. */
    {
        char missing[600], dest[600];
        FILE *probe;
        snprintf(missing, sizeof missing, "%s/nope.SAV", dir);
        snprintf(dest, sizeof dest, "%s/nope.jumped", dir);
        s_checks++;
        probe = NULL;
        if (sp_copy_file(missing, dest) == 0)
            probe = fopen(dest, "rb");
        if (probe) { fclose(probe); seed_fail("a missing source left a destination"); }
        else printf("ok: seed: a missing source copies nothing\n");
    }
}

#define SAVE_SD "/saves/UserData/4a53000a/00000001/JSRFDATA.SAV"
#define SAVE_UD "/game/UDATA/4a53000a/00000001/JSRFDATA.SAV"

int main(void)
{
    /* The story save, armed: writes divert, deletes are kept back,
     * reads follow the side file once one was written. Both host
     * layouts: UserData (Switch / Android) and UDATA (desktop). */
    expect(SAVE_SD, 1, 0, SP_OP_OPEN_WRITE, SP_DIVERT_WRITE);
    expect(SAVE_SD, 1, 0, SP_OP_DELETE, SP_KEEP_DELETE);
    expect(SAVE_SD, 1, 0, SP_OP_OPEN_READ, SP_PASS);
    expect(SAVE_SD, 1, 1, SP_OP_OPEN_READ, SP_READ_SIDE);
    expect(SAVE_UD, 1, 0, SP_OP_OPEN_WRITE, SP_DIVERT_WRITE);
    expect(SAVE_UD, 1, 0, SP_OP_DELETE, SP_KEEP_DELETE);
    expect(SAVE_UD, 1, 1, SP_OP_OPEN_READ, SP_READ_SIDE);
    /* A relative open through a directory handle resolves straight
     * into the save folder: no id components at all. The guest-name
     * match could not see this path; the host match can. */
    expect("/saves/UserData/JSRFDATA.SAV", 1, 0, SP_OP_OPEN_WRITE, SP_DIVERT_WRITE);
    /* Case does not matter, in the folder or the leaf. */
    expect("/saves/userdata/4a53000a/00000001/jsrfdata.sav", 1, 0, SP_OP_OPEN_WRITE, SP_DIVERT_WRITE);
    expect("/game/udata/4a53000a/00000001/JsRfDaTa.SaV", 1, 0, SP_OP_DELETE, SP_KEEP_DELETE);
    /* Backslash-separated host paths match too. */
    expect("C:\\saves\\UserData\\4a53000a\\00000001\\JSRFDATA.SAV", 1, 0, SP_OP_OPEN_WRITE, SP_DIVERT_WRITE);

    /* Not armed -- before any jump, or with the row off: everything
     * passes, exactly as the game has always run. */
    expect(SAVE_SD, 0, 0, SP_OP_OPEN_WRITE, SP_PASS);
    expect(SAVE_SD, 0, 0, SP_OP_DELETE, SP_PASS);
    expect(SAVE_SD, 0, 1, SP_OP_OPEN_READ, SP_PASS);

    /* Armed, but not the story save: everything passes. */
    expect("/saves/UserData/4a53000a/47450001/save.dat", 1, 1, SP_OP_OPEN_WRITE, SP_PASS);   /* a graffiti save */
    expect("/saves/UserData/4a53000a/47450001/save.dat", 1, 1, SP_OP_DELETE, SP_PASS);
    expect("/saves/UserData/4a53000a/00000001/SaveMeta.xbx", 1, 1, SP_OP_OPEN_WRITE, SP_PASS);
    expect("/saves/UserData/4a53000a/00000001/SaveMeta.xbx", 1, 1, SP_OP_DELETE, SP_PASS);
    expect("/saves/TitleData/4a53000a/JSRFDATA.SAV", 1, 1, SP_OP_OPEN_WRITE, SP_PASS);      /* title data */
    expect("/saves/TitleData/4a53000a/JSRFDATA.SAV", 1, 1, SP_OP_DELETE, SP_PASS);
    expect("/game/TDATA/4a53000a/JSRFDATA.SAV", 1, 1, SP_OP_OPEN_WRITE, SP_PASS);           /* TDATA form */
    expect("/game/data/JSRFDATA.SAV", 1, 1, SP_OP_OPEN_WRITE, SP_PASS);                    /* the game folder */
    expect("/game/UDATA-backup/JSRFDATA.SAV", 1, 1, SP_OP_OPEN_WRITE, SP_PASS);             /* the folder name must match whole */
    expect("/saves/UserData/4a53000a/00000001/JSRFDATA.SAV.jumped", 1, 1, SP_OP_OPEN_WRITE, SP_PASS);  /* the side file itself */
    expect("/saves/UserData/4a53000a/00000001/JSRFDATA.SAV.bak", 1, 1, SP_OP_DELETE, SP_PASS);
    expect(NULL, 1, 1, SP_OP_OPEN_WRITE, SP_PASS);
    expect("", 1, 1, SP_OP_DELETE, SP_PASS);

    /* The side-file predicate the disposition delete consults. */
    expect_side_pred("/saves/UserData/4a53000a/00000001/JSRFDATA.SAV.jumped", 1);
    expect_side_pred("/saves/UserData/4a53000a/00000001/JSRFDATA.SAV", 0);
    expect_side_pred("/game/data/JSRFDATA.SAV.jumped", 0);

    /* The side file's name. */
    expect_side("/saves/UserData/4a53000a/00000001/JSRFDATA.SAV",
                "/saves/UserData/4a53000a/00000001/JSRFDATA.SAV.jumped");
    { char tiny[8]; s_checks++;
      if (sp_side_name("/saves/JSRFDATA.SAV", tiny, sizeof tiny)) {
          s_failures++; printf("FAIL side_name: a short buffer was accepted\n");
      } else printf("ok: side_name refuses a short buffer\n"); }

    /* The divert's seed and no-truncate open, on real files. */
    test_seed_and_divert();

    if (s_failures) {
        printf("save_protect: %d of %d checks FAILED\n", s_failures, s_checks);
        return 1;
    }
    printf("save_protect: all %d checks pass\n", s_checks);
    return 0;
}
