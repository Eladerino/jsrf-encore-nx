/* dk_phone_packs.c -- the phone's art packs, taken in by the assembler
 * (.incbin), so nine megabytes of pictures never pass through the compiler.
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
PACK(dk_phone_silver2, "phone-silver-x2.eph");
PACK(dk_phone_silver3, "phone-silver-x3.eph");
PACK(dk_watch_pearl2, "watch-pearl-x2.eph");
PACK(dk_watch_pearl3, "watch-pearl-x3.eph");
PACK(dk_watch_deck2, "watch-deck-x2.eph");
PACK(dk_watch_deck3, "watch-deck-x3.eph");
PACK(dk_watch_spray2, "watch-spray-x2.eph");
PACK(dk_watch_spray3, "watch-spray-x3.eph");
PACK(dk_watch_cyan2, "watch-cyan-x2.eph");
PACK(dk_watch_cyan3, "watch-cyan-x3.eph");
PACK(dk_watch_silver2, "watch-silver-x2.eph");
PACK(dk_watch_silver3, "watch-silver-x3.eph");
PACK(dk_radio_pearl2, "radio-pearl-x2.eph");
PACK(dk_radio_pearl3, "radio-pearl-x3.eph");
PACK(dk_radio_deck2, "radio-deck-x2.eph");
PACK(dk_radio_deck3, "radio-deck-x3.eph");
PACK(dk_radio_spray2, "radio-spray-x2.eph");
PACK(dk_radio_spray3, "radio-spray-x3.eph");
PACK(dk_radio_cyan2, "radio-cyan-x2.eph");
PACK(dk_radio_cyan3, "radio-cyan-x3.eph");
PACK(dk_radio_silver2, "radio-silver-x2.eph");
PACK(dk_radio_silver3, "radio-silver-x3.eph");

const uint8_t *dk_phone_pack(int shell, int cover, int scale, size_t *size)
{
#define BOTH(n) { { n##2, n##2_end }, { n##3, n##3_end } }
    static const uint8_t *const at[3][5][2][2] = {
        { BOTH(dk_phone_pearl), BOTH(dk_phone_deck), BOTH(dk_phone_spray), BOTH(dk_phone_cyan), BOTH(dk_phone_silver) },
        { BOTH(dk_watch_pearl), BOTH(dk_watch_deck), BOTH(dk_watch_spray), BOTH(dk_watch_cyan), BOTH(dk_watch_silver) },
        { BOTH(dk_radio_pearl), BOTH(dk_radio_deck), BOTH(dk_radio_spray), BOTH(dk_radio_cyan), BOTH(dk_radio_silver) },
    };
#undef BOTH
    const uint8_t *const *p = at[shell < 0 || shell >= 3 ? 0 : shell][cover < 0 || cover >= 5 ? 0 : cover][scale > 2];
    *size = (size_t)(p[1] - p[0]);
    return p[0];
}
