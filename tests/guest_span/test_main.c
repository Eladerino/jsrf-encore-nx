/* Run with: python tests/guest_span/run.py
 *
 * xbox_guest_span (src/kernel/xbox_memory_layout.h), the check hand-written
 * code makes before it follows a pointer read from the game's data:
 *
 *   1. The first 64 KB hold no object: a pointer there is a null or a small
 *      number, and is refused; from XBOX_GUEST_LOW it is taken.
 *   2. The bytes must all be in the guest's RAM: to its last byte, and not
 *      one past it, nor a pointer past it, nor a count that wraps round.
 *   3. The RAM is the run's (xbox_SetTotalRam, as JSRF_RAM_MB sets it), not
 *      the console's 64 MB: with 128 MB, a pointer above 64 MB is taken.
 *   4. The readable guard beside the span check (row 1039's bitmap):
 *      an object straddling two pages, its key in the second -- object
 *      9's shape in the swap crash (row 1066). While both pages are
 *      readable both checks pass; when a teardown takes the second
 *      page the span check still passes (the old stage-key read
 *      faulted exactly there) and the readable guard refuses, for
 *      the object and for the key's own four bytes; a commit that
 *      gives the page back makes both pass again.
 *   5. guest_text: a string is copied to its end; one outside the RAM is
 *      "?"; one that runs onto a page taken away, off the end of the RAM or
 *      past the room given stops there, and is ended.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xbox_memory_layout.h"

size_t g_xbox_total_ram = XBOX_TOTAL_RAM;
uint8_t g_xbox_page_taken[XBOX_GUEST_MAX_PAGES / 8u];   /* set bit = taken away; zero = readable */

static int s_failures;

static void check(int ok, const char *what)
{
    if (!ok) {
        printf("guest_span: %s\n", what);
        s_failures++;
    }
}

static ptrdiff_t g_xbox_mem_offset;             /* the guest's address 0, as port/recomp_manual.c has it */
#include "guest_text.inc"

static void texts(void)
{
    const uint32_t size = 4u << 20;
    size_t was = g_xbox_total_ram;
    uint8_t *ram = (uint8_t *)calloc(1, size);
    char b[16];
    if (!ram) { check(0, "no memory"); return; }
    g_xbox_total_ram = size;
    g_xbox_mem_offset = (ptrdiff_t)ram;
    strcpy((char *)ram + 0x20000, "E0001 stop");
    guest_text(0x20000, b, sizeof b);
    check(!strcmp(b, "E0001 stop"), "a string is copied whole");
    guest_text(0, b, sizeof b);                 check(!strcmp(b, "?"), "a null pointer has no text");
    guest_text(0x80020000u, b, sizeof b);       check(!strcmp(b, "?"), "nor has one outside the RAM");
    memset(ram + 0x20000, 'a', 64);
    guest_text(0x20000, b, sizeof b);
    check(!strcmp(b, "aaaaaaaaaaaaaaa"), "a long one stops at the room");
    memset(ram + size - 4, 'b', 4);
    guest_text(size - 4, b, sizeof b);          check(!strcmp(b, "bbbb"), "one with no end stops at the RAM's");
    memset(ram + 0x30FFE, 'c', 8);
    xbox_guest_pages_mark(0x31000, 0x1000, 0);
    guest_text(0x30FFE, b, sizeof b);           check(!strcmp(b, "cc"), "and at a page taken away");
    xbox_guest_pages_mark(0x31000, 0x1000, 1);
    free(ram);
    g_xbox_total_ram = was;
}

int main(void)
{
    texts();
    const uint32_t ram = 64u << 20;

    check(xbox_guest_ram() == ram, "the RAM's end isn't 64 MB by default");

    /* 1. */
    check(!xbox_guest_span(0, 4), "a null taken");
    check(!xbox_guest_span(XBOX_GUEST_LOW - 4, 4), "a pointer below 64 KB taken");
    check(xbox_guest_span(XBOX_GUEST_LOW, 4), "a pointer at 64 KB refused");

    /* 2. */
    check(xbox_guest_span(ram - 4, 4), "the RAM's last word refused");
    check(xbox_guest_span(ram - 0x240u, 0x240u), "an object ending at the RAM's end refused");
    check(!xbox_guest_span(ram - 3, 4), "a word past the RAM's end taken");
    check(xbox_guest_span(ram, 0), "no bytes at the RAM's end refused");
    check(!xbox_guest_span(ram, 4), "a pointer at the RAM's end taken");
    check(!xbox_guest_span(0x80000000u, 4), "a pointer past the RAM taken");
    check(!xbox_guest_span(0xFFFFFFF0u, 0x20u), "a span that wraps round taken");
    check(!xbox_guest_span(XBOX_GUEST_LOW, 0xFFFFFFFFu), "a count past the RAM taken");

    /* 3. */
    g_xbox_total_ram = XBOX_DEVKIT_RAM;
    check(xbox_guest_ram() == (128u << 20), "the RAM's end isn't the run's");
    check(xbox_guest_span(100u << 20, 0x1000u), "a pointer above 64 MB refused with 128 MB of RAM");
    check(!xbox_guest_span((128u << 20) - 2, 4), "a word past 128 MB taken");

    /* 4. Object 9's shape: the object starts late in one page, the
     * stage key (+0x104C) sits in the next. */
    {
        const uint32_t obj = 0x026FDF70u;
        check(xbox_guest_span(obj, 0x104Cu + 4u), "object 9 out of span");
        check(xbox_guest_readable(obj, 0x104Cu + 4u), "object 9 refused while both pages live");
        xbox_guest_pages_mark(obj + 0x1000u, 4u, 0);   /* the tail page taken */
        check(xbox_guest_span(obj, 0x104Cu + 4u), "the span check lost the taken page");
        check(!xbox_guest_readable(obj, 0x104Cu + 4u), "the readable guard took a dead tail page");
        check(!xbox_guest_readable(obj + 0x104Cu, 4u), "the stage key itself read as live on a dead page");
        check(xbox_guest_readable(obj, 0x80u), "the object's live head refused with its tail");
        xbox_guest_pages_mark(obj + 0x1000u, 4u, 1);   /* the page given back */
        check(xbox_guest_readable(obj, 0x104Cu + 4u), "object 9 refused after its page came back");
    }

    if (!s_failures)
        printf("guest_span: all cases pass\n");
    return s_failures != 0;
}
