/* Run with: python tests/dir_entry/run.py */
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "kernel/kernel.h"

void xbox_log(int level, const char *subsystem, const char *fmt, ...)
{ (void)level; (void)subsystem; (void)fmt; }
const char *xbox_LookupSymbolicLink(const char *link) { (void)link; return NULL; }
void recomp_now_playing_publish(const char *artist, const char *title) { (void)artist; (void)title; }

static struct dirent s_entry;                   /* the one the stream lends out */
struct dirent *__real_readdir(DIR *d);
struct dirent *__wrap_readdir(DIR *d)
{
    struct dirent *de = __real_readdir(d);
    if (!de) return NULL;
    s_entry = *de;
    return &s_entry;
}
void __real_LeaveCriticalSection(void *cs);
void __wrap_LeaveCriticalSection(void *cs)
{
    strcpy(s_entry.d_name, "TAKEN BACK BY ANOTHER QUERY");
    __real_LeaveCriticalSection(cs);
}

int main(int argc, char **argv)
{
    static const char *const want[] = { "a.bin", "longer name.adx", "z" };
    char game[600], save[600], path[700];
    int seen[3] = { 0 }, bad = 0, n = 0;
    XBOX_ANSI_STRING name;
    XBOX_OBJECT_ATTRIBUTES oa;
    XBOX_IO_STATUS_BLOCK ios;
    HANDLE h = NULL;
    if (argc != 2) return 2;
    snprintf(game, sizeof game, "%s/game", argv[1]); mkdir(game, 0755);
    snprintf(save, sizeof save, "%s/save", argv[1]); mkdir(save, 0755);
    snprintf(path, sizeof path, "%s/Media", game); mkdir(path, 0755);
    for (int i = 0; i < 3; i++) {
        FILE *f;
        snprintf(path, sizeof path, "%s/Media/%s", game, want[i]);
        f = fopen(path, "wb");
        if (!f) return 2;
        for (int k = 0; k <= i; k++) fputc('x', f);
        fclose(f);
    }
    xbox_path_init(game, save);
    name.Buffer = (PCHAR)"D:\\Media";
    name.Length = (USHORT)strlen(name.Buffer);
    name.MaximumLength = (USHORT)(name.Length + 1);
    oa.RootDirectory = NULL; oa.ObjectName = &name; oa.Attributes = 0;
    if (xbox_NtCreateFile(&h, XBOX_GENERIC_READ, &oa, &ios, NULL, 0, 0, XBOX_FILE_OPEN,
                          XBOX_FILE_SYNCHRONOUS_IO_NONALERT | XBOX_FILE_DIRECTORY_FILE) != STATUS_SUCCESS) {
        printf("dir_entry: the folder does not open\n");
        return 1;
    }
    for (;;) {
        union { XBOX_FILE_DIRECTORY_INFORMATION info; char room[600]; } u;
        int which = -1;
        if (xbox_NtQueryDirectoryFile(h, NULL, NULL, NULL, &ios, &u, sizeof u, NULL, FALSE) != STATUS_SUCCESS) break;
        if (++n > 10) break;
        for (int i = 0; i < 3; i++)
            if (u.info.FileNameLength == strlen(want[i]) && !memcmp(u.info.FileName, want[i], strlen(want[i]))) which = i;
        if (which < 0) {
            printf("dir_entry: got \"%.*s\"\n", (int)u.info.FileNameLength, (const char *)u.info.FileName);
            bad++;
            continue;
        }
        seen[which]++;
        if (u.info.EndOfFile.QuadPart != which + 1) { printf("dir_entry: %s has another file's size\n", want[which]); bad++; }
    }
    if (n != 3 || !seen[0] || !seen[1] || !seen[2]) bad++;
    xbox_NtClose(h);
    printf("dir_entry: %d names, %d wrong\n", n, bad);
    return bad != 0;
}
