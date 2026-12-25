/*
 * kernel_memory.c - Xbox Memory Management
 *
 * Implements Mm* and NtAllocateVirtualMemory/NtFreeVirtualMemory/NtQueryVirtualMemory
 * using Win32 VirtualAlloc/VirtualFree/VirtualQuery.
 *
 * Xbox contiguous memory (MmAllocateContiguousMemory) is used for GPU-accessible
 * buffers. On Windows, actual GPU resources are handled by our D3D11 layer;
 * these allocations just need to return valid CPU-accessible memory.
 */

#include "kernel.h"
#include <string.h>
#include "xbox_memory_layout.h"   /* the guest view, for MEM_DECOMMIT and the free hook below */
#if defined(_WIN32)
/* _aligned_malloc/_aligned_free; POSIX gets them from win32_compat.h */
#include <malloc.h>
#endif

/* ============================================================================
 * Helper: Xbox protect flags → Win32 protect flags
 * ============================================================================ */

/* Achievements player-pointer guard (port/ach_runtime.c, row 1026
 * check 2): the free paths in this file tell it the range they
 * unmap, and it drops the cached player pointer when the range
 * covers the player object. Weak, and every call guarded: a flavour
 * that links this file without the achievements runtime has no
 * pointer to guard.
 *
 * The same paths feed the page-readable bitmap (xbox_guest_readable,
 * xbox_memory_layout.h, row 1039): a decommit clears the range's
 * pages, a commit sets them, and xbox_MmSetAddressProtect below
 * clears on PAGE_NOACCESS / PAGE_GUARD and sets otherwise -- the
 * protect path was the unhooked way to make a page unreadable. */
extern void ach_player_free_hook(uint32_t base, uint32_t size) __attribute__((weak));

/* Row 1066's watch (JSRF_OBJ9_WATCH, port/recomp_manual.c): the
 * take-away paths below tell it the range they took, beside the
 * free hook, and it logs any that overlap the watched object.
 * Weak and every call guarded, like the hook. */
extern void obj9_watch_note(const char *kind, uint32_t base, uint32_t size) __attribute__((weak));

static DWORD xbox_protect_to_win32(ULONG xbox_protect)
{
    /* Xbox uses the same PAGE_* constants as Windows NT */
    switch (xbox_protect & 0xFF) {
        case 0x01: return PAGE_NOACCESS;
        case 0x02: return PAGE_READONLY;
        case 0x04: return PAGE_READWRITE;
        case 0x08: return PAGE_WRITECOPY;
        case 0x10: return PAGE_EXECUTE;
        case 0x20: return PAGE_EXECUTE_READ;
        case 0x40: return PAGE_EXECUTE_READWRITE;
        default:   return PAGE_READWRITE;
    }
}

/* ============================================================================
 * Contiguous Memory (GPU-accessible on Xbox)
 * ============================================================================ */

PVOID __stdcall xbox_MmAllocateContiguousMemory(ULONG NumberOfBytes)
{
    PVOID p = VirtualAlloc(NULL, NumberOfBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    XBOX_TRACE(XBOX_LOG_MEM, "MmAllocateContiguousMemory(%u) = %p", NumberOfBytes, p);
    return p;
}

PVOID __stdcall xbox_MmAllocateContiguousMemoryEx(
    ULONG NumberOfBytes,
    ULONG_PTR LowestAcceptableAddress,
    ULONG_PTR HighestAcceptableAddress,
    ULONG Alignment,
    ULONG Protect)
{
    /*
     * Xbox requests physically contiguous, aligned memory for GPU use.
     * We can't guarantee physical contiguity on Windows, but the game's
     * CPU-side code just needs a valid pointer. GPU resources are handled
     * separately by our D3D11 layer.
     *
     * Use _aligned_malloc for alignment, then VirtualAlloc for a fallback.
     */
    PVOID p = NULL;

    if (Alignment > 0 && (Alignment & (Alignment - 1)) == 0) {
        /* Power-of-2 alignment: use _aligned_malloc */
        p = _aligned_malloc(NumberOfBytes, Alignment);
        if (p)
            memset(p, 0, NumberOfBytes);
    }

    if (!p) {
        /* Fallback: page-aligned VirtualAlloc */
        p = VirtualAlloc(NULL, NumberOfBytes, MEM_COMMIT | MEM_RESERVE,
                         xbox_protect_to_win32(Protect));
    }

    XBOX_TRACE(XBOX_LOG_MEM, "MmAllocateContiguousMemoryEx(%u, align=%u) = %p",
        NumberOfBytes, Alignment, p);
    return p;
}

VOID __stdcall xbox_MmFreeContiguousMemory(PVOID BaseAddress)
{
    XBOX_TRACE(XBOX_LOG_MEM, "MmFreeContiguousMemory(%p)", BaseAddress);
    if (!BaseAddress)
        return;

    /*
     * Determine if this was allocated with _aligned_malloc or VirtualAlloc.
     * We use VirtualQuery to check: if it's a VirtualAlloc'd region,
     * AllocationBase will equal the pointer (page-aligned).
     */
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(BaseAddress, &mbi, sizeof(mbi)) &&
        mbi.AllocationBase == BaseAddress &&
        mbi.State == MEM_COMMIT) {
        VirtualFree(BaseAddress, 0, MEM_RELEASE);
    } else {
        _aligned_free(BaseAddress);
    }
}

/* ============================================================================
 * System Memory
 * ============================================================================ */

PVOID __stdcall xbox_MmAllocateSystemMemory(ULONG NumberOfBytes, ULONG Protect)
{
    PVOID p = VirtualAlloc(NULL, NumberOfBytes, MEM_COMMIT | MEM_RESERVE,
                           xbox_protect_to_win32(Protect));
    XBOX_TRACE(XBOX_LOG_MEM, "MmAllocateSystemMemory(%u) = %p", NumberOfBytes, p);
    return p;
}

VOID __stdcall xbox_MmFreeSystemMemory(PVOID BaseAddress, ULONG NumberOfBytes)
{
    XBOX_TRACE(XBOX_LOG_MEM, "MmFreeSystemMemory(%p, %u)", BaseAddress, NumberOfBytes);
    if (BaseAddress)
        VirtualFree(BaseAddress, 0, MEM_RELEASE);
}

/* ============================================================================
 * Memory Query & Protection
 * ============================================================================ */

NTSTATUS __stdcall xbox_MmQueryStatistics(PXBOX_MM_STATISTICS MemoryStatistics)
{
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);

    if (!MemoryStatistics)
        return STATUS_INVALID_PARAMETER;

    if (!GlobalMemoryStatusEx(&ms))
        return STATUS_UNSUCCESSFUL;

    memset(MemoryStatistics, 0, sizeof(XBOX_MM_STATISTICS));
    MemoryStatistics->Length = sizeof(XBOX_MM_STATISTICS);

    /* Xbox has 64MB RAM. Report plausible values. */
    ULONG page_size = 4096;
    MemoryStatistics->TotalPhysicalPages = 64 * 1024 * 1024 / page_size; /* 16384 pages */
    MemoryStatistics->AvailablePages = (ULONG)(ms.ullAvailPhys / page_size);
    if (MemoryStatistics->AvailablePages > MemoryStatistics->TotalPhysicalPages)
        MemoryStatistics->AvailablePages = MemoryStatistics->TotalPhysicalPages / 2;

    return STATUS_SUCCESS;
}

PVOID __stdcall xbox_MmMapIoSpace(ULONG_PTR PhysicalAddress, ULONG NumberOfBytes, ULONG Protect)
{
    /* GPU register access - handled by our D3D11 layer. Return a dummy buffer. */
    PVOID p = VirtualAlloc(NULL, NumberOfBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    XBOX_TRACE(XBOX_LOG_MEM, "MmMapIoSpace(0x%08X, %u) = %p (stub)", (ULONG)PhysicalAddress, NumberOfBytes, p);
    return p;
}

VOID __stdcall xbox_MmUnmapIoSpace(PVOID BaseAddress, ULONG NumberOfBytes)
{
    XBOX_TRACE(XBOX_LOG_MEM, "MmUnmapIoSpace(%p, %u)", BaseAddress, NumberOfBytes);
    if (BaseAddress)
        VirtualFree(BaseAddress, 0, MEM_RELEASE);
}

ULONG_PTR __stdcall xbox_MmGetPhysicalAddress(PVOID BaseAddress)
{
    /* No physical address translation on Windows - return the VA as a placeholder */
    return (ULONG_PTR)BaseAddress;
}

VOID __stdcall xbox_MmPersistContiguousMemory(PVOID BaseAddress, ULONG NumberOfBytes, BOOLEAN Persist)
{
    /* Xbox: mark memory to survive soft-reboot. No-op on Windows. */
    XBOX_TRACE(XBOX_LOG_MEM, "MmPersistContiguousMemory(%p, %u, %d) - stub", BaseAddress, NumberOfBytes, Persist);
}

ULONG __stdcall xbox_MmQueryAddressProtect(PVOID VirtualAddress)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(VirtualAddress, &mbi, sizeof(mbi))) {
        /* Return the Xbox-equivalent protection */
        return mbi.Protect;
    }
    return PAGE_NOACCESS;
}

VOID __stdcall xbox_MmSetAddressProtect(PVOID BaseAddress, ULONG NumberOfBytes, ULONG NewProtect)
{
    DWORD old_protect;
    DWORD wp = xbox_protect_to_win32(NewProtect);
    /* Row 1039: a protect is the other way to make a guest page
     * unreadable, and nothing fed the guard from here. Inside the
     * guest view, record the page truth in the bitmap, and when the
     * new protection takes access away (PAGE_NOACCESS, or a guard
     * page) drop the cached player pointer like a free does.
     * Review 3: the bitmap is fed in the free order -- the clear
     * (with the hook and the watch) lands before the access goes,
     * and the set only when the grant actually landed. */
    {
        uintptr_t view = (uintptr_t)xbox_GetMemoryBase();
        uintptr_t a = (uintptr_t)BaseAddress;
        int in_view = view && a >= view && a - view < xbox_GetMappedSize();
        int takes = (wp == PAGE_NOACCESS || (NewProtect & 0x100u));
        uint32_t gbase = in_view ? (uint32_t)(a - view) : 0;
        if (in_view && takes) {
            xbox_guest_pages_mark(gbase, NumberOfBytes, 0);
            if (ach_player_free_hook)
                ach_player_free_hook(gbase, NumberOfBytes);
            if (obj9_watch_note)
                obj9_watch_note("MmSetAddressProtect", gbase, NumberOfBytes);
        }
        if (VirtualProtect(BaseAddress, NumberOfBytes, wp, &old_protect)
            && in_view && !takes)
            xbox_guest_pages_mark(gbase, NumberOfBytes, 1);
    }
    XBOX_TRACE(XBOX_LOG_MEM, "MmSetAddressProtect(%p, %u, 0x%X)", BaseAddress, NumberOfBytes, NewProtect);
}

ULONG __stdcall xbox_MmQueryAllocationSize(PVOID BaseAddress)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(BaseAddress, &mbi, sizeof(mbi))) {
        return (ULONG)mbi.RegionSize;
    }
    return 0;
}

PVOID __stdcall xbox_MmClaimGpuInstanceMemory(ULONG NumberOfBytes, PULONG NumberOfPaddingBytes)
{
    /* GPU instance memory - handled by D3D11 layer */
    if (NumberOfPaddingBytes)
        *NumberOfPaddingBytes = 0;
    PVOID p = VirtualAlloc(NULL, NumberOfBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    XBOX_TRACE(XBOX_LOG_MEM, "MmClaimGpuInstanceMemory(%u) = %p (stub)", NumberOfBytes, p);
    return p;
}

VOID __stdcall xbox_MmLockUnlockBufferPages(PVOID BaseAddress, ULONG NumberOfBytes, BOOLEAN UnlockPages)
{
    /* Page locking is not meaningful in user mode. No-op. */
    XBOX_TRACE(XBOX_LOG_MEM, "MmLockUnlockBufferPages(%p, %u, %d) - stub", BaseAddress, NumberOfBytes, UnlockPages);
}

VOID __stdcall xbox_MmLockUnlockPhysicalPage(ULONG_PTR PhysicalAddress, BOOLEAN UnlockPage)
{
    XBOX_TRACE(XBOX_LOG_MEM, "MmLockUnlockPhysicalPage(0x%08X, %d) - stub", (ULONG)PhysicalAddress, UnlockPage);
}

/* ============================================================================
 * Kernel Stack
 * ============================================================================ */

PVOID __stdcall xbox_MmCreateKernelStack(ULONG NumberOfBytes, BOOLEAN DebuggerThread)
{
    /* Allocate a stack-like region. Return the TOP of the stack (high address). */
    PVOID base = VirtualAlloc(NULL, NumberOfBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!base)
        return NULL;

    /* Xbox convention: return pointer to top of stack */
    PVOID stack_top = (PUCHAR)base + NumberOfBytes;
    XBOX_TRACE(XBOX_LOG_MEM, "MmCreateKernelStack(%u) = %p (base=%p)", NumberOfBytes, stack_top, base);
    return stack_top;
}

VOID __stdcall xbox_MmDeleteKernelStack(PVOID StackBase, PVOID StackLimit)
{
    /* StackLimit is the low address (base of VirtualAlloc), StackBase is the high address */
    XBOX_TRACE(XBOX_LOG_MEM, "MmDeleteKernelStack(base=%p, limit=%p)", StackBase, StackLimit);
    if (StackLimit)
        VirtualFree(StackLimit, 0, MEM_RELEASE);
}

/* ============================================================================
 * Virtual Memory (Nt API)
 * ============================================================================ */

NTSTATUS __stdcall xbox_NtAllocateVirtualMemory(
    PVOID* BaseAddress,
    ULONG_PTR ZeroBits,
    PSIZE_T RegionSize,
    ULONG AllocationType,
    ULONG Protect)
{
    if (!BaseAddress || !RegionSize)
        return STATUS_INVALID_PARAMETER;

    PVOID result = VirtualAlloc(*BaseAddress, *RegionSize,
                                AllocationType, xbox_protect_to_win32(Protect));
    if (!result) {
        xbox_log(XBOX_LOG_WARN, XBOX_LOG_MEM,
            "NtAllocateVirtualMemory failed: base=%p size=%u type=0x%X err=%u",
            *BaseAddress, (ULONG)*RegionSize, AllocationType, GetLastError());
        return STATUS_NO_MEMORY;
    }

    *BaseAddress = result;
    XBOX_TRACE(XBOX_LOG_MEM, "NtAllocateVirtualMemory(%p, %u) = %p",
        *BaseAddress, (ULONG)*RegionSize, result);
    /* Row 1039: a commit inside the guest view makes its pages
     * readable again (unless the protection itself denies access);
     * feed the bitmap, so a range decommitted earlier and committed
     * back reads as readable. */
    if (AllocationType & MEM_COMMIT) {
        uintptr_t view = (uintptr_t)xbox_GetMemoryBase();
        uintptr_t a = (uintptr_t)result;
        DWORD wp = xbox_protect_to_win32(Protect);
        if (view && a >= view && a - view < xbox_GetMappedSize() &&
            wp != PAGE_NOACCESS && !(Protect & 0x100u))
            xbox_guest_pages_mark((uint32_t)(a - view),
                                  (uint32_t)*RegionSize, 1);
    }
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtFreeVirtualMemory(
    PVOID* BaseAddress,
    PSIZE_T RegionSize,
    ULONG FreeType)
{
    if (!BaseAddress || !*BaseAddress)
        return STATUS_INVALID_PARAMETER;

    SIZE_T size = (FreeType & MEM_RELEASE) ? 0 : (RegionSize ? *RegionSize : 0);

#if defined(_WIN32)
    /* Guest RAM is one view of a section (xbox_memory_layout.c), and
     * VirtualFree decommits only what VirtualAlloc made: on a view it fails
     * with ERROR_INVALID_PARAMETER, every time -- 7,229 times in a 110 s run
     * of JSRF, each one a warning below. Do what the POSIX shim's VirtualFree
     * does instead: take access away from the whole pages inside the range.
     * Committing them again (NtAllocateVirtualMemory with MEM_COMMIT, or the
     * MEM_RELEASE of a heap block) already gives it back. */
    if ((FreeType & MEM_DECOMMIT) && !(FreeType & MEM_RELEASE)) {
        uintptr_t view = (uintptr_t)xbox_GetMemoryBase();
        uintptr_t a = (uintptr_t)*BaseAddress;
        if (view && a >= view && a + size <= view + xbox_GetMappedSize()) {
            uintptr_t lo = (a + 0xFFF) & ~(uintptr_t)0xFFF;
            uintptr_t hi = (a + size) & ~(uintptr_t)0xFFF;
            DWORD old;
            /* The bitmap is cleared before the access goes (review
             * 3): a reader without the guest lock is then down to
             * its own check as the only window. If the protect
             * fails the bits stay cleared -- the safe direction. */
            xbox_guest_pages_mark((uint32_t)(a - view), (uint32_t)size, 0);
            if (hi > lo && !VirtualProtect((void *)lo, hi - lo, PAGE_NOACCESS, &old)) {
                xbox_log(XBOX_LOG_WARN, XBOX_LOG_MEM,
                    "NtFreeVirtualMemory: decommit of %p (%u bytes) in the guest view failed: err=%u",
                    *BaseAddress, (ULONG)size, GetLastError());
                return STATUS_UNSUCCESSFUL;
            }
            XBOX_TRACE(XBOX_LOG_MEM, "NtFreeVirtualMemory(%p, 0x%X) in the guest view",
                *BaseAddress, FreeType);
            if (ach_player_free_hook)
                ach_player_free_hook((uint32_t)(a - view), (uint32_t)size);
            if (obj9_watch_note)
                obj9_watch_note("NtFreeVirtualMemory MEM_DECOMMIT",
                                (uint32_t)(a - view), (uint32_t)size);
            return STATUS_SUCCESS;
        }
    }
#endif

    /* Review 3 (c0f18a8 #1 and #3): a decommit's bitmap clear lands
     * here, before the VirtualFree below takes the access away. A
     * MEM_RELEASE clears nothing at all: the shim's VirtualFree
     * with size 0 unmaps nothing and the view stays mapped, so the
     * old clear -- from the release's base to the top of RAM, for a
     * base that need not be a heap-block start -- only ever lied,
     * and the lie was sticky for the session: every guarded reader
     * above that address silently switched off. */
    {
        uintptr_t view = (uintptr_t)xbox_GetMemoryBase();
        uintptr_t a = (uintptr_t)*BaseAddress;
        if (view && a >= view && a - view < xbox_GetMappedSize()
            && !(FreeType & MEM_RELEASE) && size)
            xbox_guest_pages_mark((uint32_t)(a - view), (uint32_t)size, 0);
    }

    if (!VirtualFree(*BaseAddress, size, FreeType)) {
        xbox_log(XBOX_LOG_WARN, XBOX_LOG_MEM,
            "NtFreeVirtualMemory failed: base=%p type=0x%X err=%u",
            *BaseAddress, FreeType, GetLastError());
        return STATUS_UNSUCCESSFUL;
    }

    XBOX_TRACE(XBOX_LOG_MEM, "NtFreeVirtualMemory(%p, 0x%X)", *BaseAddress, FreeType);

    {
        uintptr_t view = (uintptr_t)xbox_GetMemoryBase();
        uintptr_t a = (uintptr_t)*BaseAddress;
        if (view && a >= view && a - view < xbox_GetMappedSize()) {
            uint32_t gbase = (uint32_t)(a - view);
            if (!(FreeType & MEM_RELEASE) && size) {
                if (ach_player_free_hook)
                    ach_player_free_hook(gbase, (uint32_t)size);
                if (obj9_watch_note)
                    obj9_watch_note("NtFreeVirtualMemory MEM_DECOMMIT",
                                    gbase, (uint32_t)size);
            } else if (FreeType & MEM_RELEASE) {
                /* Nothing was unmapped (above), so no bitmap clear.
                 * The free hook still drops cached pointers over
                 * the range, as review 2 accepted -- a dropped
                 * pointer re-points next frame; a cleared bit did
                 * not -- and this line shows whether a title ever
                 * releases an address the heap does not know as a
                 * block start (the bridge's block releases do not
                 * reach here). */
                uint32_t range = (uint32_t)(xbox_GetMappedSize() - gbase);
                xbox_log(XBOX_LOG_INFO, XBOX_LOG_MEM,
                    "NtFreeVirtualMemory: MEM_RELEASE of %p reached the kernel free; not a heap block release",
                    *BaseAddress);
                if (ach_player_free_hook)
                    ach_player_free_hook(gbase, range);
                if (obj9_watch_note)
                    obj9_watch_note("NtFreeVirtualMemory", gbase, range);
            }
        }
    }

    if (FreeType & MEM_RELEASE)
        *BaseAddress = NULL;

    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtQueryVirtualMemory(
    PVOID BaseAddress,
    PVOID MemoryInformation,
    ULONG MemoryInformationLength,
    PULONG ReturnLength)
{
    MEMORY_BASIC_INFORMATION mbi;

    if (!VirtualQuery(BaseAddress, &mbi, sizeof(mbi)))
        return STATUS_INVALID_PARAMETER;

    /*
     * Xbox NtQueryVirtualMemory returns a MEMORY_BASIC_INFORMATION-like struct.
     * Copy what fits into the caller's buffer.
     */
    ULONG copy_size = (MemoryInformationLength < sizeof(mbi)) ? MemoryInformationLength : (ULONG)sizeof(mbi);
    memcpy(MemoryInformation, &mbi, copy_size);

    if (ReturnLength)
        *ReturnLength = copy_size;

    return STATUS_SUCCESS;
}
