/* dk_phone_packs.c -- the phone's art packs, taken in by the assembler
 * (.incbin), so four megabytes of pictures never pass through the compiler.
 * PHONE_ART_DIR is the folder they are in, from CMakeLists.txt. */
#include "dk_phone_packs.h"

#if defined(__APPLE__)
#define SECT ".section __TEXT,__const\n"
#define DONE ".text\n"
#define SYM(n) "_" #n
#elif defined(_WIN32)
#define SECT ".section .rdata,\"dr\"\n"
#define DONE ".text\n"
#define SYM(n) #n
#else
#define SECT ".pushsection .rodata.phone,\"a\"\n"
#define DONE ".popsection\n"
#define SYM(n) #n
#endif

#define PACK(n, file) \
    __asm__(SECT ".globl " SYM(n) "\n.globl " SYM(n##_end) "\n.balign 16\n" \
            SYM(n) ":\n.incbin \"" PHONE_ART_DIR "/" file "\"\n" SYM(n##_end) ":\n.byte 0\n.balign 16\n" DONE); \
    extern const uint8_t n[], n##_end[]

PACK(dk_phone_pearl2, "phone-pearl-x2.eph");
PACK(dk_phone_pearl3, "phone-pearl-x3.eph");
PACK(dk_phone_deck2, "phone-deck-x2.eph");
PACK(dk_phone_deck3, "phone-deck-x3.eph");
PACK(dk_phone_spray2, "phone-spray-x2.eph");
PACK(dk_phone_spray3, "phone-spray-x3.eph");
PACK(dk_phone_cyan2, "phone-cyan-x2.eph");
PACK(dk_phone_cyan3, "phone-cyan-x3.eph");
PACK(dk_phone_watch2, "phone-watch-x2.eph");
PACK(dk_phone_watch3, "phone-watch-x3.eph");

const uint8_t *dk_phone_pack(int cover, int scale, size_t *size)
{
    static const uint8_t *const at[5][2][2] = {
        { { dk_phone_pearl2, dk_phone_pearl2_end }, { dk_phone_pearl3, dk_phone_pearl3_end } },
        { { dk_phone_deck2, dk_phone_deck2_end }, { dk_phone_deck3, dk_phone_deck3_end } },
        { { dk_phone_spray2, dk_phone_spray2_end }, { dk_phone_spray3, dk_phone_spray3_end } },
        { { dk_phone_cyan2, dk_phone_cyan2_end }, { dk_phone_cyan3, dk_phone_cyan3_end } },
        { { dk_phone_watch2, dk_phone_watch2_end }, { dk_phone_watch3, dk_phone_watch3_end } },
    };
    const uint8_t *const *p = at[cover < 0 || cover >= 5 ? 0 : cover][scale > 2];
    *size = (size_t)(p[1] - p[0]);
    return p[0];
}
