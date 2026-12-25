/* What the menu and the phone's screen answer, over recomp_manual.c's weak
 * definitions (run.py); and the few things the rest of the port sets up
 * or asks for on the way. */
#include <stddef.h>
size_t g_xbox_total_ram = 0x4000000;
void nv2a_set_wide_scene(int on) { (void)on; }
void recomp_trace_enable_hooks(void) {}
int stays, closer, mode_pref = 1, drag_flags;
float drag_yaw, drag_pitch;
int nv_window_pref_rstick_camera(void) { return mode_pref; }
int nv_window_pref_rstick_stays(void) { return stays; }
int nv_window_pref_camera_close(void) { return closer; }
int nv_window_touch_look(float *yaw, float *pitch)
{
    int f = drag_flags;
    *yaw = drag_yaw; *pitch = drag_pitch;
    drag_flags = 0; drag_yaw = drag_pitch = 0;
    return f;
}
