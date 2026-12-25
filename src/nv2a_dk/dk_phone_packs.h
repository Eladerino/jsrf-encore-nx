/* dk_phone_packs.h -- the Encore phone's art, built into the program:
 * phone/phone-<cover>-x<scale>.eph, by PH_COVER_* and scale (2 or 3). */
#ifndef DK_PHONE_PACKS_H
#define DK_PHONE_PACKS_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
const uint8_t *dk_phone_pack(int cover, int scale, size_t *size);
#ifdef __cplusplus
}
#endif
#endif
