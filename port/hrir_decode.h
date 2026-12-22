/* hrir_decode.h -- D9: the HRIR tap decode, and 3D sound on/off.
 *
 * The pure decode lives here so it can be checked on a computer
 * (tests/hrir_decode); the runtime switch lives in
 * src/apu/apu_vp.c, beside the voice processor that reads it.
 *
 * The terms (Handoffs row 852, D9):
 *  - SET_HRIR taps arrive as bytes in a sign/exponent/mantissa
 *    format: sign bit 7, exponent bits 4-6, mantissa bits 0-3,
 *    magnitude = (e ? (16+m) << (e-1) : m) / 2048. The decode the
 *    tree inherited treated the byte as a plain signed value over
 *    128 (int8_to_float in src/apu/fpconv.h), which reads every
 *    tap wrong -- small taps far too loud, the largest at half
 *    scale. hrir_decode below is the hardware format, written
 *    from the formula. int8_to_float itself is untouched: the
 *    HRIR path was its only caller in apu_vp.c, and the helper
 *    stays for any other format that wants it.
 *  - HEADPHONES 3D SOUND on the AUDIO page, off by default: on
 *    sets RECOMP_APU_HRTF=1, which is the seed the APU's HRTF
 *    gate (g_config.audio.hrtf in apu_vp.c) reads -- the row
 *    pushes the same switch live, so the row and the variable
 *    agree. The Switch APU thread cost with it on is still owed
 *    (console down); no default changes on a guess.
 */
#ifndef JSRF_HRIR_DECODE_H
#define JSRF_HRIR_DECODE_H

#include <stdint.h>

/* One HRIR tap byte, decoded: sign bit 7, exponent bits 4-6,
 * mantissa bits 0-3; magnitude = (e ? (16+m) << (e-1) : m) / 2048,
 * signed by the sign bit. The largest tap is 1984/2048. */
static inline float hrir_decode(uint8_t b)
{
    unsigned e = (unsigned)(b >> 4) & 7u;
    unsigned m = (unsigned)b & 15u;
    unsigned mag = e ? ((16u + m) << (e - 1u)) : m;
    float v = (float)mag / 2048.0f;
    return (b & 0x80u) ? -v : v;
}

/* ---- the runtime (src/apu/apu_vp.c) ----------------------------- */
#ifdef __cplusplus
extern "C" {
#endif
/* The row's live value, pushed by its setter (and sampled at every
 * menu open). Before any push: off, unless RECOMP_APU_HRTF says
 * otherwise -- that variable is the switch's seed, and the row
 * writes it too, so the two never disagree. */
void encore_hrtf_set_enabled(int on);
int  encore_hrtf_enabled(void);
#ifdef __cplusplus
}
#endif

#endif /* JSRF_HRIR_DECODE_H */
