/*
 * encore_menu_gl.h -- JSRF Encore's settings menu (the Switch's, from
 * src/nv2a_dk) over nv2a_gl's SDL window on Android. The same entry
 * points as src/menu/menu_sdl.h, so nv2a_gl.c calls it the same way;
 * xbox_MenuIsOpen and xbox_MenuSetOpen are the menu core's own
 * (nv2a_dk_menu.c).
 */
#ifndef ENCORE_MENU_GL_H
#define ENCORE_MENU_GL_H

#include <SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

int  xbox_MenuInit(SDL_Window *window, void *gl_context, const char *about_gpu,
                   const char *about_gl);
int  xbox_MenuEvent(const SDL_Event *ev);
void xbox_MenuFrame(void);
void xbox_MenuDraw(void);
void xbox_MenuBusy(const char *what, int done, int total);
void xbox_MenuCorner(const char *text);
int  xbox_MenuIsOpen(void);
void xbox_MenuSetOpen(int on);

/* The picture rect nv2a_gl's present last blitted to (x, y, w, h, in
 * the window's framebuffer, top-left origin): the HUD anchors to it. */
void encore_menu_set_pic_rect(int x, int y, int w, int h);

/* The finger, from the Android activity (port/android/jsrf_android.c):
 * position as a fraction of the screen, down 1/0. Any thread. */
void encore_menu_touch(float fx, float fy, int down);
/* Open (1) or close (0) at the next drawn frame, from any thread. */
void encore_menu_request_open(int on);

#ifdef __cplusplus
}
#endif

#endif /* ENCORE_MENU_GL_H */
