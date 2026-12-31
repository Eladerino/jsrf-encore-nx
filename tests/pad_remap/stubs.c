/* The engine as the menu core sees it, switched off: every piece answers
 * "nothing going on", so nv2a_dk_menu.c links and its rows can be driven.
 * No shared header here, so each stub can be a bare name. */
#include <stdint.h>
#include <stddef.h>
#define Z(name) int name(void) { return 0; }
Z(dk_ui_aniso_index) Z(dk_ui_at_prove) Z(dk_ui_draws) Z(dk_ui_ez_test) Z(dk_ui_fps_drw_state)
Z(dk_ui_fps_ms_state) Z(dk_ui_fps_state) Z(dk_ui_frames) Z(dk_ui_gpu_slow_ms) Z(dk_ui_hitch_ms)
Z(dk_ui_nodraw) Z(dk_ui_post_aa) Z(dk_ui_post_crt) Z(dk_ui_post_sharp) Z(dk_ui_post_vig)
Z(dk_ui_request_at_prove) Z(dk_ui_request_ez_test) Z(dk_ui_request_fps) Z(dk_ui_request_fps_cap)
Z(dk_ui_request_fps_drw) Z(dk_ui_request_fps_ms) Z(dk_ui_request_gpu_slow_ms) Z(dk_ui_request_hitch_ms)
Z(dk_ui_request_music) Z(dk_ui_request_nodraw) Z(dk_ui_request_scale) Z(dk_ui_request_seethru)
Z(dk_ui_request_tex_every) Z(dk_ui_seethru)
Z(dk_ui_request_trace) Z(dk_ui_scale_choice) Z(dk_ui_set_post_aa) Z(dk_ui_set_post_crt)
Z(dk_ui_set_post_sharp) Z(dk_ui_set_post_vig) Z(dk_ui_tex_every) Z(dk_ui_trace)
Z(nv2a_set_wide_stretch) Z(nv2a_set_widescreen) Z(nv2a_wide_stretch) Z(nv2a_widescreen)
Z(recomp_cheat_infinite_cans_state) Z(recomp_cheat_infinite_cans_toggle) Z(recomp_cheat_refill_cans)
Z(recomp_cheat_teleport_position) Z(recomp_cheat_teleport_ready) Z(recomp_cheat_teleport_request)
Z(recomp_custom_track_request) Z(recomp_custom_track_state) Z(recomp_district_music_get)
Z(recomp_district_music_set) Z(recomp_map_jump_available) Z(recomp_map_jump_request)
Z(recomp_mission_redirect_state) Z(recomp_mission_redirect_toggle) Z(recomp_music_now_id)
Z(recomp_music_track_cancel) Z(recomp_music_track_pending) Z(recomp_music_track_request) Z(recomp_hud_hidden)
Z(xbox_music_mix_override) Z(xbox_now_playing_enable) Z(xbox_now_playing_poll)
Z(xbox_cutscene_live)   /* the menu toggle's cutscene fence (issue #80): no cutscene in this world */
float dk_ui_scale_fixed(void) { return -1.0f; }
const char *dk_ui_scale_name(void) { return "1X"; }
const char *dk_ui_data_dir(void) { return "."; }
const char *recomp_version(void) { return "test"; }
const char *recomp_custom_track_name(void) { return ""; }
void recomp_custom_track_label(const char *leaf, char *out, size_t n) { (void)leaf; if (n) out[0] = 0; }
void recomp_track_remove_request(const char *leaf) { (void)leaf; }
void xbox_save_protect_set_enabled(int on) { (void)on; }  /* item 17: the menu pushes the row into the kernel */
/* The Android tree's menu asks for these too, so the suite links there as well. */
Z(recomp_cheat_full_cans) Z(recomp_cheat_full_health) Z(recomp_cheat_no_damage_state)
Z(recomp_cheat_no_damage_toggle) Z(recomp_cheat_player_pose) Z(recomp_cheat_position_restore)
Z(recomp_cheat_restart_request) Z(recomp_cheat_stage_unlock_state) Z(recomp_cheat_stage_unlock_toggle)
Z(xbox_current_stage) Z(menu_pause_notify) Z(menu_pause_set_enabled)
Z(recomp_grfi_tag_count) Z(recomp_grfi_tag_label) Z(recomp_grfi_tag_hash) Z(recomp_grfi_remove_request)
Z(recomp_grfi_change_seed) Z(recomp_grfi_change_ready) Z(recomp_grfi_change_size_name)
Z(recomp_grfi_change_size_label) Z(recomp_grfi_change_design_count)
Z(recomp_grfi_change_design_label) Z(recomp_grfi_change_design_current)
Z(recomp_grfi_change_request) Z(recomp_grfi_change_can) Z(recomp_grfi_change_result) Z(recomp_grfi_change_refresh)
Z(recomp_skater_change_ready) Z(recomp_skater_count) Z(recomp_skater_now)
Z(phone_map_state) Z(phone_map_garage) Z(phone_map_marks_get) Z(recomp_grfi_change_design_key)
Z(recomp_grfi_tag_key)   /* the design pictures (GRAFFITI previews): no design has one here */
void ph_tag_room(int pic, int *w, int *h) { (void)pic; *w = *h = 0; }
void phone_tags_again(void) { }
const void *phone_tags_get(const void *k, int *s) { (void)k; *s = 0; return 0; }
void recomp_skater_pick(int i) { (void)i; }
const char *recomp_skater_name(int i) { (void)i; return ""; }
const void *phone_map_get(void) { return 0; }
void recomp_skater_change_request(void) { }
void recomp_music_restart_request(void) { }
void recomp_music_back_request(void) { }
const char *recomp_custom_tracks_dir(void) { return ""; }
const char *recomp_graffiti_import_dir(void) { return ""; }
const char *xbox_stage_name(void) { return ""; }
int dk_ui_fb_w(void) { return 1280; }
int dk_ui_fb_h(void) { return 720; }
