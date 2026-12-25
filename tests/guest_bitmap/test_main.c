/* tests/guest_bitmap -- the real kernel memory paths over a real
 * mapping (review 3, c0f18a8 #1's test ask).
 *
 * Where tests/ach_tick drives SIMULATIONS of the kernel's free /
 * protect / commit calls over a fake space, this suite links the
 * real src/kernel/kernel_memory.c and the real POSIX Win32 shim
 * (src/platform/win32_compat.c) over a 64 MB reservation that
 * stands in for the guest view, and drives the actual entry points:
 * xbox_NtFreeVirtualMemory, xbox_NtAllocateVirtualMemory and
 * xbox_MmSetAddressProtect. After every call it compares the
 * page-taken bitmap (xbox_guest_readable, the real inline) against
 * the host truth -- whether a read of the page actually faults,
 * probed under a SIGSEGV handler.
 *
 * The invariant the bitmap exists for is one-directional: it must
 * never call a page readable while the host says it cannot be
 * read. The other direction -- the bitmap calling a page taken
 * while the host still allows the read -- is the documented
 * err-wide direction (a sub-page take-away, a guard protect the
 * shim cannot express) and is asserted as such where it is
 * expected, never as an exact match.
 *
 * The headline case is 7: a MEM_RELEASE of a non-heap-start
 * address. The shim's VirtualFree with size 0 unmaps nothing and
 * the view stays mapped, so the bitmap must not change at all --
 * the old code cleared from the release's base to the top of RAM
 * and silently switched every guarded reader above it off for the
 * session. The free hook still fires for the range (the
 * conservative pointer drop review 2 accepted), the watch is
 * told, and the release is logged.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <signal.h>
#include <setjmp.h>
#include <sys/mman.h>
#include <unistd.h>

#include "kernel.h"
#include "xbox_memory_layout.h"
#include "win32_compat.h"

/* The shim's header does not name the guard bit; the kernel paths
 * test it as the literal 0x100, as does this suite. */
#ifndef PAGE_GUARD
#define PAGE_GUARD 0x100u
#endif

#define FAKE_RAM (64u << 20)

static uint8_t *s_view;

/* The layout header's storage and the view accessors, over the
 * reservation: the run's RAM size, the page-taken bitmap
 * (zero-filled: no page taken away yet, as in the real build), and
 * the base / size the kernel paths consult. */
size_t g_xbox_total_ram = FAKE_RAM;
uint8_t g_xbox_page_taken[XBOX_GUEST_MAX_PAGES / 8u];
void *xbox_GetMemoryBase(void) { return s_view; }
size_t xbox_GetMappedSize(void) { return FAKE_RAM; }

/* The log, captured: the MEM_RELEASE line is part of the fix. */
static int s_release_logged;
void xbox_log(int level, const char *subsystem, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    (void)level; (void)subsystem;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (strstr(buf, "MEM_RELEASE of") && strstr(buf, "reached the kernel free"))
        s_release_logged = 1;
}

/* The free hook and the object-9 watch, defined strongly so the
 * suite can see the kernel call them (both are weak externs in
 * kernel_memory.c). */
static int s_hook_calls;
static uint32_t s_hook_base, s_hook_size;
void ach_player_free_hook(uint32_t base, uint32_t size)
{
    s_hook_calls++;
    s_hook_base = base;
    s_hook_size = size;
}
static int s_watch_calls;
static char s_watch_kind[64];
static uint32_t s_watch_base, s_watch_size;
void obj9_watch_note(const char *kind, uint32_t base, uint32_t size)
{
    s_watch_calls++;
    snprintf(s_watch_kind, sizeof s_watch_kind, "%s", kind);
    s_watch_base = base;
    s_watch_size = size;
}

/* ---- the host truth ------------------------------------------------ */

static sigjmp_buf s_jb;
static void on_fault(int sig)
{
    (void)sig;
    siglongjmp(s_jb, 1);
}

static int probe_readable(uint32_t va)
{
    if (sigsetjmp(s_jb, 1) == 0) {
        volatile uint8_t b = s_view[va];
        (void)b;
        return 1;
    }
    return 0;
}

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

/* The hard invariant: never "readable" over a page that faults. */
static void check_never_lies(uint32_t va)
{
    if (!probe_readable(va))
        CHECK(xbox_guest_readable(va, 1) == 0);
}

/* Bitmap and host agree exactly (page-aligned operations). */
static void check_exact(uint32_t va)
{
    CHECK(xbox_guest_readable(va, 1) == probe_readable(va));
}

/* ---- the drivers ---------------------------------------------------- */

static NTSTATUS nt_free(uint32_t va, uint32_t size, ULONG type)
{
    PVOID base = s_view + va;
    SIZE_T sz = size;
    return xbox_NtFreeVirtualMemory(&base, &sz, type);
}

static NTSTATUS nt_alloc_commit(uint32_t va, uint32_t size, ULONG protect)
{
    PVOID base = s_view + va;
    SIZE_T sz = size;
    return xbox_NtAllocateVirtualMemory(&base, 0, &sz, MEM_COMMIT, protect);
}

int main(void)
{
    struct sigaction sa;
    static const uint32_t sample[] = {
        0x010000, 0x100000, 0x101000, 0x200000, 0x300000, 0x400000,
        0x600000, 0x800000, 0x2000000, 0x3FFF000
    };
    int before[sizeof sample / sizeof sample[0]];
    unsigned i;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_fault;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);

    s_view = win32_reserve_address_space(NULL, FAKE_RAM);
    CHECK(s_view != NULL);
    if (!s_view) return 1;
    CHECK(mprotect(s_view, FAKE_RAM, PROT_READ | PROT_WRITE) == 0);

    /* 1: boot state -- nothing taken away, everything reads, and
     * the two agree across the whole space. */
    for (i = 0; i < sizeof sample / sizeof sample[0]; i++)
        check_exact(sample[i]);

    /* 2: a decommit takes exactly its pages; bitmap and host
     * agree; the hook and the watch are told the same range. */
    s_hook_calls = 0; s_watch_calls = 0;
    CHECK(nt_free(0x100000, 0x2000, MEM_DECOMMIT) == 0);
    CHECK(probe_readable(0x100000) == 0);
    CHECK(probe_readable(0x101000) == 0);
    CHECK(probe_readable(0x102000) == 1);
    check_exact(0x100000);
    check_exact(0x101000);
    check_exact(0x102000);
    CHECK(s_hook_calls == 1 && s_hook_base == 0x100000 && s_hook_size == 0x2000);
    CHECK(s_watch_calls == 1
          && strcmp(s_watch_kind, "NtFreeVirtualMemory MEM_DECOMMIT") == 0
          && s_watch_base == 0x100000 && s_watch_size == 0x2000);

    /* 3: a commit through NtAllocateVirtualMemory gives the pages
     * back, bitmap first-class (this is the feed that repairs a
     * range decommitted earlier). */
    CHECK(nt_alloc_commit(0x100000, 0x2000, PAGE_READWRITE) == 0);
    check_exact(0x100000);
    check_exact(0x101000);

    /* 4: MmSetAddressProtect to PAGE_NOACCESS and back, page
     * aligned: exact both ways. */
    xbox_MmSetAddressProtect(s_view + 0x200000, 0x1000, PAGE_NOACCESS);
    CHECK(probe_readable(0x200000) == 0);
    check_exact(0x200000);
    xbox_MmSetAddressProtect(s_view + 0x200000, 0x1000, PAGE_READWRITE);
    CHECK(probe_readable(0x200000) == 1);
    check_exact(0x200000);

    /* 5: a sub-page NOACCESS. The host keeps the page (no whole
     * page inside the range); the bitmap errs wide and calls the
     * whole touched page taken -- the safe direction, and the only
     * mismatch allowed. The neighbour is untouched, and a
     * page-wide grant restores the exact match. */
    xbox_MmSetAddressProtect(s_view + 0x300800, 0x100, PAGE_NOACCESS);
    CHECK(probe_readable(0x300000) == 1);
    CHECK(xbox_guest_readable(0x300000, 1) == 0);
    CHECK(xbox_guest_readable(0x301000, 1) == 1);
    check_never_lies(0x300000);
    xbox_MmSetAddressProtect(s_view + 0x300000, 0x1000, PAGE_READWRITE);
    check_exact(0x300000);

    /* 6: a guard protect. The shim cannot express a guard page
     * (xbox_protect_to_win32 masks the guard bit out, so the host
     * page stays readable), but the bitmap still records the
     * take-away: the safe direction again. */
    xbox_MmSetAddressProtect(s_view + 0x400000, 0x1000, PAGE_READWRITE | PAGE_GUARD);
    CHECK(probe_readable(0x400000) == 1);
    CHECK(xbox_guest_readable(0x400000, 1) == 0);
    check_never_lies(0x400000);
    xbox_MmSetAddressProtect(s_view + 0x400000, 0x1000, PAGE_READWRITE);
    check_exact(0x400000);

    /* 7: the headline -- a MEM_RELEASE of a non-heap-start address
     * changes NOTHING in the bitmap and nothing in the host, while
     * a live region far above the release's base stays readable
     * (the old code cleared it, for the session). The hook still
     * drops pointers over the range, the watch is told, and the
     * release is logged. */
    for (i = 0; i < sizeof sample / sizeof sample[0]; i++)
        before[i] = xbox_guest_readable(sample[i], 1);
    CHECK(xbox_guest_readable(0x800000, 1) == 1);
    CHECK(probe_readable(0x800000) == 1);
    s_hook_calls = 0; s_watch_calls = 0; s_release_logged = 0;
    CHECK(nt_free(0x100000, 0x2000, MEM_RELEASE) == 0);
    for (i = 0; i < sizeof sample / sizeof sample[0]; i++) {
        CHECK(xbox_guest_readable(sample[i], 1) == before[i]);
        check_never_lies(sample[i]);
    }
    CHECK(xbox_guest_readable(0x800000, 1) == 1);
    CHECK(probe_readable(0x800000) == 1);
    CHECK(s_hook_calls == 1 && s_hook_base == 0x100000
          && s_hook_size == FAKE_RAM - 0x100000);
    CHECK(s_watch_calls == 1 && strcmp(s_watch_kind, "NtFreeVirtualMemory") == 0);
    CHECK(s_release_logged == 1);

    /* 8: a decommit of size zero unmaps nothing, clears nothing,
     * and tells nobody. */
    s_hook_calls = 0; s_watch_calls = 0;
    CHECK(nt_free(0x500000, 0, MEM_DECOMMIT) == 0);
    CHECK(s_hook_calls == 0 && s_watch_calls == 0);
    check_exact(0x500000);

    /* 9: a sub-page decommit. The host takes nothing (no whole
     * page inside); the bitmap's clear errs wide over the touched
     * page; a commit of the page restores the exact match. */
    CHECK(nt_free(0x600800, 0x100, MEM_DECOMMIT) == 0);
    CHECK(probe_readable(0x600000) == 1);
    CHECK(xbox_guest_readable(0x600000, 1) == 0);
    CHECK(xbox_guest_readable(0x601000, 1) == 1);
    CHECK(nt_alloc_commit(0x600000, 0x1000, PAGE_READWRITE) == 0);
    check_exact(0x600000);

    /* 10: the invariant, swept over the whole space. */
    for (i = 0; i < FAKE_RAM >> 12; i += 0x100)
        check_never_lies(i << 12);

    if (fails) {
        fprintf(stderr, "guest_bitmap: %d failure(s)\n", fails);
        return 1;
    }
    printf("guest_bitmap: all cases passed\n");
    return 0;
}
