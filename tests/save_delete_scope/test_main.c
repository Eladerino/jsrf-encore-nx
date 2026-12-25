/* Run with: python tests/save_delete_scope/run.py
 *
 * A small stand-in for the title's side of the kernel. Each command below is
 * made the way a recompiled title makes it: arguments on the guest stack, the
 * call through the thunk table, guest structures in guest memory. So the
 * bridge's own reading of OBJECT_ATTRIBUTES is under test, not only the file
 * layer behind it. run.py builds the folders, gives the commands and compares
 * the folders afterwards.
 *
 * The recursive delete is written from its described behaviour: list a folder
 * one name at a time, open each name relative to the folder's handle, go into
 * folders, mark files for deletion, then mark the folder itself.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "kernel/kernel.h"
#include "kernel/xbox_memory_layout.h"

extern RECOMP_TLS uint32_t g_eax, g_esp;
extern ptrdiff_t g_xbox_mem_offset;
typedef void (*recomp_func_t)(void);
recomp_func_t recomp_lookup_kernel(uint32_t xbox_va);
void xbox_kernel_set_thunk_address(uint32_t xbox_va, uint32_t count);

/* What the kernel objects reach outside themselves; no file call uses any. */
volatile uint32_t g_recomp_tick;
recomp_func_t recomp_lookup(uint32_t va) { (void)va; return NULL; }
recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }
void recomp_now_playing_publish(const char *artist, const char *title) { (void)artist; (void)title; }
void xbox_log(int level, const char *subsystem, const char *fmt, ...)
{ (void)level; (void)subsystem; (void)fmt; }

enum { IoCreateSymbolicLink = 67, NtClose = 187, NtCreateFile = 190, NtDeleteFile = 195,
       NtOpenFile = 202, NtQueryDirectoryFile = 207, NtQueryFullAttributesFile = 210,
       NtSetInformationFile = 226 };
static const uint32_t k_ordinals[] = {
    IoCreateSymbolicLink, NtClose, NtCreateFile, NtDeleteFile, NtOpenFile,
    NtQueryDirectoryFile, NtQueryFullAttributesFile, NtSetInformationFile };
#define N_ORDINALS (sizeof k_ordinals / sizeof k_ordinals[0])

#define RAM_BYTES   (64u << 20)
#define THUNKS      0x00300000u
#define STACK_TOP   0x00200000u
#define SCRATCH     0x00100000u     /* out-parameters and structures */
#define DOS_DEVICES 0xFFFFFFFDu     /* what XAPI passes as RootDirectory */

static uint8_t *ram;
#define G32(va) (*(uint32_t *)(ram + (va)))
#define G16(va) (*(uint16_t *)(ram + (va)))

static uint32_t kcall(uint32_t ordinal, int argc, const uint32_t *argv)
{
    uint32_t top = g_esp, i;
    for (i = 0; k_ordinals[i] != ordinal; i++) {}
    while (argc--) { g_esp -= 4; G32(g_esp) = argv[argc]; }
    g_esp -= 4; G32(g_esp) = 0x00012345u;      /* return address */
    recomp_lookup_kernel(G32(THUNKS + i * 4))();
    if (g_esp != top) { fprintf(stderr, "ordinal %u left the stack uneven\n", ordinal); exit(3); }
    return g_eax;
}

/* An ANSI_STRING at va with its text behind it. */
static uint32_t ansi(uint32_t va, const char *text)
{
    G16(va) = (uint16_t)strlen(text);
    G16(va + 2) = (uint16_t)(strlen(text) + 1);
    G32(va + 4) = va + 8;
    strcpy((char *)ram + va + 8, text);
    return va;
}

static uint32_t oa(uint32_t root, const char *name)
{
    uint32_t va = SCRATCH + 0x100;
    G32(va) = root;
    G32(va + 4) = ansi(SCRATCH + 0x200, name);
    G32(va + 8) = 0x40;                        /* OBJ_CASE_INSENSITIVE */
    return va;
}

static uint32_t open_at(uint32_t root, const char *name, int folder, uint32_t disposition, uint32_t *h)
{
    uint32_t access = XBOX_DELETE | XBOX_SYNCHRONIZE | (folder ? 1u : 0);
    uint32_t options = folder ? XBOX_FILE_DIRECTORY_FILE : XBOX_FILE_NON_DIRECTORY_FILE;
    uint32_t st;
    G32(SCRATCH) = 0;
    if (disposition == XBOX_FILE_OPEN) {
        uint32_t a[] = { SCRATCH, access, oa(root, name), SCRATCH + 16, 7, options };
        st = kcall(NtOpenFile, 6, a);
    } else {
        uint32_t a[] = { SCRATCH, access | XBOX_GENERIC_WRITE, oa(root, name), SCRATCH + 16, 0,
                         0x80, 7, disposition, options };
        st = kcall(NtCreateFile, 9, a);
    }
    *h = G32(SCRATCH);
    return st;
}

static void close_guest(uint32_t h) { kcall(NtClose, 1, &h); }

static uint32_t mark_deleted(uint32_t h)
{
    uint32_t a[] = { h, SCRATCH + 16, SCRATCH + 32, 1, XboxFileDispositionInformation };
    ram[SCRATCH + 32] = 1;
    return kcall(NtSetInformationFile, 5, a);
}

/* The next name in an open folder: 0 at the end. */
static int next_entry(uint32_t h, int first, char *name, int *folder)
{
    const uint32_t info = SCRATCH + 0x1000;
    uint32_t a[] = { h, 0, 0, 0, SCRATCH + 16, info, 0x200, 1,
                     first ? ansi(SCRATCH + 0x40, "*") : 0, 0 };
    XBOX_FILE_DIRECTORY_INFORMATION *e = (void *)(ram + info);
    uint32_t st = kcall(NtQueryDirectoryFile, 10, a);
    if (st) return 0;
    memcpy(name, e->FileName, e->FileNameLength);
    name[e->FileNameLength] = 0;
    *folder = (e->FileAttributes & XBOX_FILE_ATTRIBUTE_DIRECTORY) != 0;
    return 1;
}

/* An unfixed kernel leads this in circles, so it has limits of its own. */
#define MAX_DEPTH 64
static int s_steps_left = 20000;

static void delete_tree(uint32_t folder, int depth, int stop_on_error)
{
    char name[256];
    int first = 1, is_folder;
    while (s_steps_left-- > 0 && next_entry(folder, first, name, &is_folder)) {
        uint32_t child;
        first = 0;
        if (open_at(folder, name, is_folder, XBOX_FILE_OPEN, &child)) {
            if (stop_on_error) return;
            continue;
        }
        if (!is_folder) mark_deleted(child);
        else if (depth < MAX_DEPTH) delete_tree(child, depth + 1, stop_on_error);
        close_guest(child);
    }
    mark_deleted(folder);
}

static uint32_t parse_root(const char *arg, uint32_t *close_it)
{
    uint32_t h = 0;
    *close_it = 0;
    if (!strcmp(arg, "none")) return 0;
    if (!strcmp(arg, "dos")) return DOS_DEVICES;
    if (!strcmp(arg, "stale")) return 0x48000123u;     /* a token nothing holds */
    if (open_at(DOS_DEVICES, arg, 1, XBOX_FILE_OPEN, &h)) { fprintf(stderr, "no folder %s\n", arg); exit(3); }
    return *close_it = h;
}

/* test GAME SAVE [-l LINK TARGET]... COMMAND ARGS */
int main(int argc, char **argv)
{
    const char *cmd;
    uint32_t root, owned, h, st, i;
    int a = 3;

    ram = calloc(1, RAM_BYTES);
    g_xbox_mem_offset = (ptrdiff_t)ram;
    g_esp = STACK_TOP;
    for (i = 0; i < N_ORDINALS; i++) G32(THUNKS + i * 4) = 0x80000000u | k_ordinals[i];
    xbox_kernel_set_thunk_address(THUNKS, N_ORDINALS);
    /* As every platform's start-up does: the game folder is the working folder. */
    if (chdir(argv[1])) return 3;
    xbox_path_init(argv[1], argv[2]);
    xbox_kernel_bridge_init();

    for (; !strcmp(argv[a], "-l"); a += 3) {
        uint32_t l[] = { ansi(SCRATCH + 0x200, argv[a + 1]), ansi(SCRATCH + 0x400, argv[a + 2]) };
        if (kcall(IoCreateSymbolicLink, 2, l)) return 3;
    }
    cmd = argv[a++];
    (void)argc;

    if (!strcmp(cmd, "tree")) {                 /* tree FOLDER stop|on */
        st = open_at(0, argv[a], 1, XBOX_FILE_OPEN, &h);
        if (!st) { delete_tree(h, 0, !strcmp(argv[a + 1], "stop")); close_guest(h); }
    } else if (!strcmp(cmd, "list")) {          /* list FOLDER */
        char name[256];
        int folder;
        st = open_at(DOS_DEVICES, argv[a], 1, XBOX_FILE_OPEN, &h);
        for (i = 1; !st && next_entry(h, i, name, &folder); i = 0) printf("%s\n", name);
    } else {                                    /* COMMAND ROOT NAME */
        root = parse_root(argv[a], &owned);
        if (!strcmp(cmd, "delete-path")) {
            uint32_t p = oa(root, argv[a + 1]);
            st = kcall(NtDeleteFile, 1, &p);
        } else if (!strcmp(cmd, "delete-file") || !strcmp(cmd, "delete-folder")) {
            st = open_at(root, argv[a + 1], !strcmp(cmd, "delete-folder"), XBOX_FILE_OPEN, &h);
            if (!st) { st = mark_deleted(h); close_guest(h); }
        } else if (!strcmp(cmd, "open") || !strcmp(cmd, "create")) {
            st = open_at(root, argv[a + 1], 0, cmd[0] == 'o' ? XBOX_FILE_OPEN : XBOX_FILE_OPEN_IF, &h);
            if (!st) close_guest(h);
        } else if (!strcmp(cmd, "attributes")) {
            uint32_t q[] = { oa(root, argv[a + 1]), SCRATCH + 0x1000 };
            st = kcall(NtQueryFullAttributesFile, 2, q);
        } else return 3;
        if (owned) close_guest(owned);
    }
    printf("status %08X\n", st);
    return 0;
}
