/* What is around the hooks, over recomp_manual.c's weak definitions (run.py). */
#include <stddef.h>
#include <string.h>
size_t g_xbox_total_ram = 0x4000000;
void nv2a_set_wide_scene(int on) { (void)on; }
void recomp_trace_enable_hooks(void) {}
int saved[3] = { 100, 100, 100 }, asked_file;
int encore_cfg_get(const char *key, int def)
{
    if (!strcmp(key, "voice_fix")) return 0;    /* it looks for a file */
    if (strncmp(key, "vol_", 4)) return def;
    asked_file++;
    return saved[!strcmp(key, "vol_music") ? 0 : !strcmp(key, "vol_effects") ? 1 : 2];
}
