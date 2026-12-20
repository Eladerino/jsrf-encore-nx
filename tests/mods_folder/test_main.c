/* Run with: python tests/mods_folder/run.py
 *
 * The read-only mods folder (src/kernel/kernel_mods.c). Compiles the real
 * path, mods and file layers; only logging, the symbolic-link table and the
 * now-playing banner are stubbed. The run gets fresh game, save and mods
 * folders, side by side, as on the Switch (switch/jsrf-encore/game, save,
 * mods).
 *
 * What must hold:
 *   - a pack's file is what the title reads, for a plain open and by size;
 *   - the game folder and the pack never change, even when the title opens
 *     the file asking to write;
 *   - an open that creates or truncates is never redirected;
 *   - the later pack by name wins a shared file;
 *   - names starting with '.' and loose files in mods/ are ignored, but a
 *     loose Media folder counts as a pack that every named pack beats;
 *   - matching ignores case;
 *   - with no mods folder nothing changes;
 *   - a replaced song shows its name file's title and artist, or the pack's
 *     name, never the stock song's; a stock song keeps its own name; a
 *     custom track's name file wins over its file name.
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
static char s_np[256];
void recomp_now_playing_publish(const char *artist, const char *title)
{ snprintf(s_np, sizeof s_np, "%s|%s", artist ? artist : "", title ? title : ""); }
void xbox_now_playing_notify_leaf(const char *leaf);
void xbox_now_playing_notify_custom(const char *path);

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

static void slurp(const char *dir, const char *rel, char *out, size_t n)
{
    char path[512];
    FILE *f;
    size_t got;
    snprintf(path, sizeof path, "%s/%s", dir, rel);
    f = fopen(path, "rb");
    assert(f);
    got = fread(out, 1, n - 1, f);
    out[got] = 0;
    fclose(f);
}

static void oa_for(const char *xbox_path, XBOX_ANSI_STRING *name, XBOX_OBJECT_ATTRIBUTES *oa)
{
    name->Buffer = (PCHAR)xbox_path;
    name->Length = (USHORT)strlen(xbox_path);
    name->MaximumLength = (USHORT)(name->Length + 1);
    oa->RootDirectory = NULL;
    oa->ObjectName = name;
    oa->Attributes = 0;
}

static NTSTATUS open_xbox(const char *xbox_path, ACCESS_MASK access, ULONG disposition, HANDLE *h)
{
    XBOX_ANSI_STRING name;
    XBOX_OBJECT_ATTRIBUTES oa;
    XBOX_IO_STATUS_BLOCK ios;
    oa_for(xbox_path, &name, &oa);
    *h = NULL;
    return xbox_NtCreateFile(h, access, &oa, &ios, NULL, 0, 0, disposition,
                             XBOX_FILE_SYNCHRONOUS_IO_NONALERT);
}

/* What the title reads from a plain read-only open, as text. */
static void read_xbox(const char *xbox_path, char *out, size_t n)
{
    HANDLE h;
    XBOX_IO_STATUS_BLOCK ios;
    LARGE_INTEGER off;
    off.QuadPart = 0;
    assert(open_xbox(xbox_path, XBOX_GENERIC_READ, XBOX_FILE_OPEN, &h) == STATUS_SUCCESS);
    memset(out, 0, n);
    xbox_NtReadFile(h, NULL, NULL, NULL, &ios, out, (ULONG)(n - 1), &off);
    out[ios.Information] = 0;
    assert(xbox_NtClose(h) == STATUS_SUCCESS);
}

static long long size_by_path(const char *xbox_path)
{
    XBOX_ANSI_STRING name;
    XBOX_OBJECT_ATTRIBUTES oa;
    XBOX_FILE_NETWORK_OPEN_INFORMATION info;
    oa_for(xbox_path, &name, &oa);
    assert(xbox_NtQueryFullAttributesFile(&oa, &info) == STATUS_SUCCESS);
    return (long long)info.EndOfFile.QuadPart;
}

int main(int argc, char **argv)
{
    char buf[256];
    HANDLE h;
    XBOX_IO_STATUS_BLOCK ios;
    LARGE_INTEGER off;
    assert(argc == 2);
    snprintf(s_root, sizeof s_root, "%s", argv[1]);
    snprintf(s_game, sizeof s_game, "%s/game", s_root);
    snprintf(s_save, sizeof s_save, "%s/save", s_root);
    snprintf(s_mods, sizeof s_mods, "%s/mods", s_root);
    mkdirs(s_game);
    mkdirs(s_save);

    put(s_game, "Media/Mark/TEX/grf_0_1.prs", "stock graffiti");
    put(s_game, "Media/Z_ADX/BGM/song.adx", "stock song");
    put(s_game, "Media/other.bin", "stock other");

    /* No mods folder: the stock files, and no table. */
    xbox_path_init(s_game, s_save);
    assert(xbox_mods_count() == 0);
    read_xbox("D:\\Media\\Mark\\TEX\\grf_0_1.prs", buf, sizeof buf);
    assert(!strcmp(buf, "stock graffiti"));

    /* Two packs, a hidden file, a hidden folder and a loose file. The pack
     * names differ only in case from the order they sort in, and the pack's
     * paths use another case than the game folder. */
    put(s_mods, "alpha/media/mark/tex/GRF_0_1.PRS", "alpha graffiti!");
    put(s_mods, "alpha/Media/Z_ADX/BGM/song.adx", "alpha song");
    put(s_mods, "Bravo/Media/Z_ADX/BGM/song.adx", "bravo song wins");
    put(s_mods, "alpha/Media/._other.bin", "mac junk");
    put(s_mods, "alpha/.hidden/Media/other.bin", "hidden");
    put(s_mods, ".off/Media/other.bin", "hidden pack");
    put(s_mods, "Media/other.bin", "loose under mods");   /* no pack folder */
    put(s_mods, "media/Mark/TEX/grf_0_1.prs", "loose graffiti");
    put(s_mods, "readme.txt", "loose file");
    xbox_path_init(s_game, s_save);
    /* grf (loose, then alpha), song (alpha then Bravo), loose other.bin */
    assert(xbox_mods_count() == 3);

    read_xbox("D:\\Media\\Mark\\TEX\\grf_0_1.prs", buf, sizeof buf);
    assert(!strcmp(buf, "alpha graffiti!"));
    assert(size_by_path("D:\\Media\\Mark\\TEX\\grf_0_1.prs") == (long long)strlen("alpha graffiti!"));
    read_xbox("d:\\media\\z_adx\\bgm\\SONG.ADX", buf, sizeof buf);
    assert(!strcmp(buf, "bravo song wins"));

    /* A "Media" folder straight under mods/ is files dropped in without a
     * pack: they apply, and a named pack beats them. */
    read_xbox("D:\\Media\\other.bin", buf, sizeof buf);
    assert(!strcmp(buf, "loose under mods"));

    /* Asked to write: the pack's copy opens read-only and a write fails;
     * neither file changes. */
    assert(open_xbox("D:\\Media\\Mark\\TEX\\grf_0_1.prs",
                     XBOX_GENERIC_READ | XBOX_GENERIC_WRITE, XBOX_FILE_OPEN, &h) == STATUS_SUCCESS);
    off.QuadPart = 0;
    assert(xbox_NtWriteFile(h, NULL, NULL, NULL, &ios, (PVOID)"XX", 2, &off) != STATUS_SUCCESS);
    assert(xbox_NtClose(h) == STATUS_SUCCESS);
    slurp(s_mods, "alpha/media/mark/tex/GRF_0_1.PRS", buf, sizeof buf);
    assert(!strcmp(buf, "alpha graffiti!"));
    slurp(s_game, "Media/Mark/TEX/grf_0_1.prs", buf, sizeof buf);
    assert(!strcmp(buf, "stock graffiti"));

    /* An open that truncates is not redirected: it acts on the game folder
     * as before, and the pack's file is untouched. */
    assert(open_xbox("D:\\Media\\Z_ADX\\BGM\\song.adx",
                     XBOX_GENERIC_WRITE, XBOX_FILE_OVERWRITE_IF, &h) == STATUS_SUCCESS);
    assert(xbox_NtClose(h) == STATUS_SUCCESS);
    slurp(s_mods, "Bravo/Media/Z_ADX/BGM/song.adx", buf, sizeof buf);
    assert(!strcmp(buf, "bravo song wins"));

    /* A save path is never redirected, even if a pack has the same name. */
    put(s_mods, "alpha/TitleData/slot.dat", "pack save");
    xbox_path_init(s_game, s_save);
    assert(open_xbox("T:\\slot.dat", XBOX_GENERIC_READ | XBOX_GENERIC_WRITE,
                     XBOX_FILE_OPEN_IF, &h) == STATUS_SUCCESS);
    assert(xbox_NtClose(h) == STATUS_SUCCESS);
    slurp(s_mods, "alpha/TitleData/slot.dat", buf, sizeof buf);
    assert(!strcmp(buf, "pack save"));
    {   char p[512]; struct stat st;
        snprintf(p, sizeof p, "%s/TitleData/slot.dat", s_save);
        assert(stat(p, &st) == 0 && st.st_size == 0); }

    /* Song names: Bravo replaces song.adx with no name file, so its pack
     * name shows. A name file (BOM, CRLF, trailing space) names it. */
    put(s_game, "Media/Z_ADX/BGM/concept.adx", "stock concept");
    xbox_path_init(s_game, s_save);
    xbox_now_playing_notify_leaf("song.adx");
    assert(!strcmp(s_np, "|Bravo"));
    xbox_now_playing_notify_leaf("concept");
    assert(!strcmp(s_np, "Hideki Naganuma|The Concept of Love"));
    put(s_mods, "Bravo/Media/Z_ADX/BGM/song.txt", "\xEF\xBB\xBFMy Own Song  \r\nSome Artist\r\n");
    put(s_mods, "Charlie/Media/Z_ADX/BGM/CONCEPT.ADX", "charlie concept");
    put(s_mods, "Charlie/Media/Z_ADX/BGM/CONCEPT.txt", "Only A Title");
    xbox_path_init(s_game, s_save);
    xbox_now_playing_notify_leaf("SONG");
    assert(!strcmp(s_np, "Some Artist|My Own Song"));
    xbox_now_playing_notify_leaf("concept.adx");
    assert(!strcmp(s_np, "|Only A Title"));
    {   char p[512];
        snprintf(p, sizeof p, "%s/custom_tracks/Late_Night_Tag.adx", s_root);
        xbox_now_playing_notify_custom(p);
        assert(!strcmp(s_np, "|Late_Night_Tag.adx"));
        put(s_root, "custom_tracks/Late_Night_Tag.txt", "Late Night Tag\nDJ Somebody");
        xbox_now_playing_notify_custom(p);
        assert(!strcmp(s_np, "DJ Somebody|Late Night Tag"));
        put(s_root, "custom_tracks/Late_Night_Tag.txt", "\n");
        xbox_now_playing_notify_custom(p);
        assert(!strcmp(s_np, "|Late_Night_Tag.adx"));
    }

    printf("mods folder: all checks passed\n");
    return 0;
}
