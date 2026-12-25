/* dk_phone_imgui.h -- the Encore phone on the overlay (dk_phone_imgui.cpp). */
#ifndef DK_PHONE_IMGUI_H
#define DK_PHONE_IMGUI_H

struct ImDrawList;

/* What the phone is stood on this frame. */
struct DkPhonePlace {
    float x, y, w, h;           /* the game's picture, in output pixels */
    float controls;             /* 0: home, the bottom left corner. Else Android's touch controls are up, and
                                 * this is where the ones on the left end, across the screen in output pixels:
                                 * the phone stands just past them, between the stick and the skater. */
};

/* Move the phone on by a frame. 1 when there is something to draw. Once a present, on the overlay's thread. */
int dk_phone_tick(void);
/* Draw it: first on the list, so the Deck lies over it. */
void dk_phone_draw(ImDrawList *dl, const DkPhonePlace &at, int fb_w, int fb_h);
extern "C" int dk_phone_is_up(void);     /* open or opening: the D-pad is its; any thread */
/* 1 while it is up at home: it stands on the area's label, which steps out. */
int dk_phone_on_label(void);
/* The rest is for Android's touch controls, any thread.
 * Where the controls on the left end, as a part of the screen's width; 0 when
 * none are up. */
extern "C" {
void dk_phone_set_controls(float fx);
float dk_phone_controls(void);
/* A finger on it, as parts of the screen across and down. */
void dk_phone_finger(float fx, float fy, int what);
/* 0 not to be had now, 1 shut and ready, 2 up, with its box in parts of the
 * screen (left, top, right, bottom). */
int dk_phone_where(float box[4]);
/* The PHONE button by the touch controls: open it, or shut it from any
 * screen. */
void dk_phone_button(void);
}

#endif
