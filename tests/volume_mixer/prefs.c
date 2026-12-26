/* What is around the hooks, over recomp_manual.c's weak definitions (run.py). */
#include <stddef.h>
#include <string.h>
size_t g_xbox_total_ram = 0x4000000;
void nv2a_set_wide_scene(int on) { (void)on; }
void recomp_trace_enable_hooks(void) {}
int saved[4] = { 100, 100, 100, 100 }, saved_voice = 100, asked_file;
int encore_cfg_get(const char *key, int def)
{
    int i;
    if (!strcmp(key, "voice_fix")) return 0;    /* it looks for a file */
    if (strncmp(key, "vol_", 4)) return def;
    asked_file++;
    if (!strcmp(key, "vol_voice")) return saved_voice;  /* the key the split replaced */
    i = !strcmp(key, "vol_music") ? 0 : !strcmp(key, "vol_effects") ? 1 : !strcmp(key, "vol_character") ? 2 : 3;
    return saved[i] <= -1000 ? def : saved[i];          /* -1000: the key was never written */
}
