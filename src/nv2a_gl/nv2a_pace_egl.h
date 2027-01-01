/* When a frame was finished and when it was shown: Android's answer
 * (EGL_ANDROID_get_frame_timestamps). On the thread the window's context is
 * current on. See nv2a_pace_meter.h. */
#ifndef NV2A_PACE_EGL_H
#define NV2A_PACE_EGL_H
#include <stdint.h>

/* Before a swap: the frame's number in *id. 0: the system can't say, for
 * good (and said why in the log). -1: not for this frame. 2: as 1, and the
 * window is a new one, so frames asked about so far have no answer. */
int pace_egl_next(uint64_t *id);
/* A frame's two moments in seconds of CLOCK_MONOTONIC, or PM_PENDING or
 * PM_NEVER. 0 if it is no longer known. */
int pace_egl_ask(uint64_t id, double *ready, double *shown);
/* Before a swap: when the next frame is wanted on the display, in seconds of
 * CLOCK_MONOTONIC; 0: as soon as it is ready. The system shows it at the first
 * refresh after that (EGL_ANDROID_presentation_time). 0 if it can't be asked,
 * for good (and said why in the log). */
int pace_egl_show(double when);
/* Are the times of pace_egl_ask the display's own, and not the compositor's? */
int pace_egl_display(void);
/* Seconds between two refreshes of the display, 0 if not known. */
double pace_egl_refresh(void);
#endif
