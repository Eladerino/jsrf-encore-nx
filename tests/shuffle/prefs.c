/* What the menu answers, over recomp_manual.c's weak definitions (run.py). */
#include <stddef.h>
size_t g_xbox_total_ram = 0x4000000;
void nv2a_set_wide_scene(int on) { (void)on; }
void recomp_trace_enable_hooks(void) {}
int mode, hold;
int air = 100, bsteer = 100;
int nv_window_pref_air_steer(void) { return air; }
int nv_window_pref_boost_steer(void) { return bsteer; }
int nv_window_pref_air_dash(void) { return mode == 2; }
int nv_window_pref_boost_hold(void) { return hold; }
int shmode, shsteer = 100, shspeed = 100, shlean = 100;
int nv_window_pref_shuffle_mode(void) { return shmode; }
int nv_window_pref_shuffle_steer(void) { return shsteer; }
int nv_window_pref_shuffle_speed(void) { return shspeed; }
int nv_window_pref_shuffle_lean(void) { return shlean; }
