/* nv2a_dk_imgui_dk.h -- the settings menu's Dear ImGui renderer
 * backend for deko3d (nv2a_dk_imgui_dk.cpp). */
#ifndef NV2A_DK_IMGUI_DK_H
#define NV2A_DK_IMGUI_DK_H

struct ImDrawData;

/* Compile the overlay shaders (uam, the route this build compiles
 * every shader by) and set the renderer's ImGui backend flags.
 * Returns false on failure; the menu then stays shut and says why
 * in the log, once. */
bool dk_imgui_backend_init(void);

/* Record ImGui's draw data into the renderer's current command
 * buffer, over the bound swapchain image (ww x wh pixels). Called
 * from present(), after the game picture. No state is saved or
 * restored: the backend binds everything it uses, and the game's
 * next frame rebinds its own (frame_state in nv2a_dk.c), the same
 * convention the old menu's clears relied on. */
void dk_imgui_render(ImDrawData *d, int ww, int wh);

/* What the picture holds, kept aside while a piece is drawn over it, so the
 * piece can fade as one (dk_hudkit.h, HkStep). Each backend has one of these:
 * here, and gl/encore_menu_gl.cpp for OpenGL. */
struct ImDrawList;
struct ImDrawCmd;
struct DkKeep { int level, x0, y0, x1, y1; };   /* pixels, from the top left */

/* Room for so many levels of it at w x h: how many there is room for, 0 and
 * things fade the plain way. Called with the picture bound, on the thread
 * that draws. */
enum { DK_KEEP_LEVELS = 2 };                    /* HK_FADE_LEVELS */
int dk_imgui_keep_room(int levels, int w, int h);

/* In a draw list (ImDrawList::AddCallback, a DkKeep as its data): keep what
 * is in that box now. */
void dk_imgui_keep(const ImDrawList *list, const ImDrawCmd *cmd);

/* Where it is then: the texture, as big as the picture, and whether its first
 * row is the bottom one. */
unsigned long long dk_imgui_keep_tex(int level, bool *bottom_up);

#endif /* NV2A_DK_IMGUI_DK_H */
