/* Deko3D's lightweight controller menu. */
#ifndef NV2A_DK_MENU_H
#define NV2A_DK_MENU_H

#include <stdint.h>

enum {
    DK_MENU_UP       = 1u << 0,
    DK_MENU_DOWN     = 1u << 1,
    DK_MENU_LEFT     = 1u << 2,
    DK_MENU_RIGHT    = 1u << 3,
    DK_MENU_SELECT   = 1u << 4,
    DK_MENU_CANCEL   = 1u << 5,
    DK_MENU_TAB_LEFT = 1u << 6,
    DK_MENU_TAB_RIGHT= 1u << 7,
    DK_MENU_SEC_PREV = 1u << 8,  /* ZL: the GRAFFITI look's section step back */
    DK_MENU_SEC_NEXT = 1u << 9,  /* ZR: and on */
};

#ifdef __cplusplus
extern "C" {
#endif
int  xbox_MenuIsOpen(void);
void xbox_MenuSetOpen(int on);
void nv2a_dk_menu_input(uint32_t buttons);
#ifdef __cplusplus
}
#endif

/* The Controller page's press-to-bind (src/input/pad_remap.h). Called on
 * every poll while the menu is open, with the buttons held on that port;
 * returns 1 while the press belongs to the BUTTONS row, so the caller keeps
 * it from the menu. The cancel returns 1 if there was one to call off. */
int  nv2a_dk_menu_capture(int port, uint16_t held, uint32_t now_ms);
int  nv2a_dk_menu_capture_cancel(void);

#endif
