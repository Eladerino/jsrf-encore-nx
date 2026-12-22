/* Taking a half-made imported save away must take that save and nothing else.
 * Runs over the real path and file layers with the game's own U: link, from
 * inside the game folder as the phone does, with a file of each name that
 * must survive beside it. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "kernel/kernel.h"
#pragma GCC diagnostic ignored "-Wunused-function"
#include "graffiti_import.h"

void xbox_log(int level, const char *subsystem, const char *fmt, ...)
{ (void)level; (void)subsystem; (void)fmt; }
void recomp_now_playing_publish(const char *artist, const char *title)
{ (void)artist; (void)title; }
const char *xbox_LookupSymbolicLink(const char *link)
{ return strcmp(link, "\\??\\U:") == 0 ? "\\Device\\Harddisk0\\Partition1\\UDATA\\5345000a" : NULL; }

static void put(const char *path)
{ FILE *f = fopen(path, "w"); assert(f); fputs("x", f); fclose(f); }
static int there(const char *path)
{ struct stat st; return stat(path, &st) == 0; }

static const char *const keep[] = {
    "default.xbe", "save.dat", "SaveMeta.xbx", "../options.txt",
    "UDATA/5345000a/AAAA/save.dat", "UDATA/5345000a/AAAA/SaveMeta.xbx",
};
static void all_kept(void)
{ for (size_t i = 0; i < sizeof keep / sizeof keep[0]; i++) assert(there(keep[i])); }

int main(int argc, char **argv)
{
    assert(argc == 3 && chdir(argv[1]) == 0);
    xbox_path_init(argv[1], argv[2]);
    mkdir("UDATA", 0755); mkdir("UDATA/5345000a", 0755);
    mkdir("UDATA/5345000a/AAAA", 0755); mkdir("UDATA/5345000a/BBBB", 0755);
    for (size_t i = 0; i < sizeof keep / sizeof keep[0]; i++) put(keep[i]);

    put("UDATA/5345000a/BBBB/save.dat");
    put("UDATA/5345000a/BBBB/SaveMeta.xbx");
    {   /* The repair pass must find a save where the game's link puts it. */
        char path[768];
        assert(xbox_host_path("U:\\BBBB\\save.dat", path, sizeof path));
        assert(strstr(path, "/game/UDATA/5345000a/BBBB/save.dat") && there(path));
    }
    assert(grfi_partial_remove("U:\\BBBB\\save.dat", xbox_delete_path) == 3);
    assert(!there("UDATA/5345000a/BBBB"));
    all_kept();

    /* Failed before the save file was made: only the folder and its record. */
    mkdir("UDATA/5345000a/BBBB", 0755);
    put("UDATA/5345000a/BBBB/SaveMeta.xbx");
    assert(grfi_partial_remove("U:\\BBBB\\", xbox_delete_path) == 2);
    assert(!there("UDATA/5345000a/BBBB"));
    all_kept();

    assert(grfi_partial_remove("U:\\", xbox_delete_path) == 0);
    assert(grfi_partial_remove("U:\\..\\save.dat", xbox_delete_path) == 0);
    assert(grfi_partial_remove("save.dat", xbox_delete_path) == 0);
    assert(grfi_partial_remove("", xbox_delete_path) == 0);
    all_kept();
    puts("graffiti import: a failed import removes its own save only");
    return 0;
}
