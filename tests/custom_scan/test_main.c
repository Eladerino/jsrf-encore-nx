/* Run with: python tests/custom_scan/run.py
 *
 * What must hold:
 *   - only a real ADX header is listed; the rest is counted as skipped;
 *   - a track is listed by the name the Deck shows for it, sorted by
 *     that name, and its file name stays beside it for the pick;
 *   - two tracks of one name both say which file they are;
 *   - a long name is cut on a whole character;
 *   - the folder's own files (titles.txt, name files, an unfinished
 *     import's folder) are not tracks;
 *   - 64 at most.
 */
#include <assert.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* the storage declared above row_nchoices */
#define CUSTOM_MAX 64
#define CUSTOM_NAME_MAX 96
#define CUSTOM_LABEL_MAX 96
static char s_custom_leaf[CUSTOM_MAX][CUSTOM_NAME_MAX];
static char s_custom_label[CUSTOM_MAX][CUSTOM_LABEL_MAX];
static const char *s_custom_names[CUSTOM_MAX];
static int s_custom_count, s_custom_invalid, s_custom_capped;

static const char *k_named[][2] = {
    { "aisle10.adx", "Zebra Crossing" }, { "koto.adx", "Acquire - 2 Mello" },
    { "answer.adx", "Same Name" }, { "bounce.adx", "same name" },
    { "long.adx", "This title runs on"
        "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
        "\xC3\xA9\xC3\xA9\xC3\xA9" },
};
static void recomp_custom_track_label(const char *leaf, char *out, size_t n)
{
    size_t i;
    snprintf(out, n, "%s", leaf);
    for (i = 0; i < sizeof k_named / sizeof k_named[0]; i++)
        if (!strcmp(k_named[i][0], leaf)) snprintf(out, n, "%s", k_named[i][1]);
}

#include "customscan.inc"

static void put(const char *dir, const char *leaf, int good)
{
    unsigned char b[80] = { 0x80, 0, 0, 0x20, 3, 18, 4, 2, 0, 0, 0xAC, 0x44, 0, 0x10, 0, 0, 0, 0, 4 };
    char path[512];
    FILE *f;
    if (!good) memcpy(b, "ID3", 3);
    snprintf(path, sizeof path, "%s/%s", dir, leaf);
    f = fopen(path, "wb");
    assert(f);
    fwrite(b, 1, sizeof b, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    char path[512];
    int i;
    assert(argc == 2);
    put(argv[1], "aisle10.adx", 1);
    put(argv[1], "koto.adx", 1);
    put(argv[1], "answer.adx", 1);
    put(argv[1], "bounce.adx", 1);
    put(argv[1], "long.adx", 1);
    put(argv[1], "Midnight_Run.ADX", 1);
    put(argv[1], "renamed_mp3.adx", 0);
    put(argv[1], "titles.txt", 1);
    put(argv[1], "aisle10.txt", 1);
    snprintf(path, sizeof path, "%s/.import", argv[1]);
    mkdir(path, 0755);
    custom_scan_dir(argv[1]);
    assert(s_custom_count == 6 && s_custom_invalid == 1 && !s_custom_capped);
    assert(!strcmp(s_custom_names[0], "Acquire - 2 Mello") && !strcmp(s_custom_leaf[0], "koto.adx"));
    assert(!strcmp(s_custom_names[1], "Midnight_Run.ADX"));
    assert(!strcmp(s_custom_names[2], "Same Name (answer.adx)") && !strcmp(s_custom_leaf[2], "answer.adx"));
    assert(!strcmp(s_custom_names[3], "same name (bounce.adx)") && !strcmp(s_custom_leaf[3], "bounce.adx"));
    assert(!strncmp(s_custom_names[4], "This title", 10));
    assert(strlen(s_custom_names[4]) == 94 && !strcmp(s_custom_names[4] + 90, "xx\xC3\xA9"));
    assert(!strcmp(s_custom_names[5], "Zebra Crossing") && !strcmp(s_custom_leaf[5], "aisle10.adx"));

    for (i = 0; i < 70; i++) {
        snprintf(path, sizeof path, "n%02d.adx", i);
        put(argv[1], path, 1);
    }
    custom_scan_dir(argv[1]);
    assert(s_custom_count == 64 && s_custom_capped);
    printf("custom scan: all checks passed\n");
    return 0;
}
