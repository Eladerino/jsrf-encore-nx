/* Run with: python tests/launcher_cfg/run.py */
#include <stdio.h>
#include <stdio_ext.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wchar.h>

#define MAX_PATH 260
#define MOVEFILE_REPLACE_EXISTING 1
#define _snwprintf swprintf
static wchar_t g_cfg[MAX_PATH] = L"settings";
static char s_name[2][600];
static const char *narrow(int i, const wchar_t *w) { wcstombs(s_name[i], w, sizeof s_name[i]); return s_name[i]; }
static FILE *_wfopen(const wchar_t *p, const wchar_t *m) { return fopen(narrow(0, p), narrow(1, m)); }
static int MoveFileExW(const wchar_t *a, const wchar_t *b, int f)
{ (void)f; return rename(narrow(0, a), narrow(1, b)) == 0; }
static int DeleteFileW(const wchar_t *p) { return remove(narrow(0, p)) == 0; }

static int s_full;                              /* the disk is full as the copy closes */
int __real_fclose(FILE *f);
int __wrap_fclose(FILE *f)
{
    int writing = s_full && __fwriting(f);
    int r = __real_fclose(f);
    return writing ? EOF : r;
}
#include <stdio_ext.h>
#include "cfg.inc"

static int fails;
#define CHECK(x) do { if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static char *slurp(const char *p, size_t *n)
{
    static char b[20000];
    FILE *f = fopen(p, "rb");
    *n = f ? fread(b, 1, sizeof b - 1, f) : 0;
    if (f) fclose(f);
    b[*n] = 0;
    return b;
}
static void spill(const char *text) { FILE *f = fopen("settings", "wb"); fputs(text, f); fclose(f); }

int main(void)
{
    static char big[7000], want[9000];
    char v[64];
    size_t n;
    cfg_set("scale", "2");
    CHECK(!strcmp(slurp("settings", &n), "scale=2\n"));
    spill("a=1\nscale=2\nwide=1");               /* no newline at the end */
    cfg_set("scale", "3");
    CHECK(!strcmp(slurp("settings", &n), "a=1\nwide=1\nscale=3\n"));
    CHECK(cfg_get("scale", v, sizeof v) && !strcmp(v, "3"));

    /* a line longer than the launcher's buffer, with text in it that would
     * read as the key if its pieces were taken for lines */
    memset(big, 'x', 6500);
    memcpy(big, "long=", 5);
    memcpy(big + 2047, "scale=9", 7);
    snprintf(want, sizeof want, "%s\nb=2\n", big);
    spill(want);
    cfg_set("scale", "4");
    snprintf(want, sizeof want, "%s\nb=2\nscale=4\n", big);
    CHECK(!strcmp(slurp("settings", &n), want));
    /* and one that goes, goes whole */
    cfg_set("long", "0");
    CHECK(!strcmp(slurp("settings", &n), "b=2\nscale=4\nlong=0\n"));

    /* the disk fills as the copy closes: the settings stay, and no copy is left */
    s_full = 1;
    cfg_set("scale", "1");
    s_full = 0;
    CHECK(!strcmp(slurp("settings", &n), "b=2\nscale=4\nlong=0\n"));
    CHECK(access("settings.tmp", F_OK) != 0);
    printf("launcher_cfg: %d failed\n", fails);
    return fails != 0;
}
