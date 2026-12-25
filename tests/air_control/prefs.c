/* What the menu answers, over recomp_manual.c's weak definitions (run.py). */
#include <stddef.h>
size_t g_xbox_total_ram = 0x4000000;
void nv2a_set_wide_scene(int on) { (void)on; }
void recomp_trace_enable_hooks(void) {}
int mode, hold;
int nv_window_pref_air_control(void) { return mode; }
int nv_window_pref_boost_hold(void) { return hold; }
