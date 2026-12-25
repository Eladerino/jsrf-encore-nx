# JSRF Encore's settings menu on Android: the Switch menu's core
# (../nv2a_dk_menu.c), its Dear ImGui front-end (../nv2a_dk_menu_imgui.cpp,
# with its game-assets skin) and the HUD styles' shapes (../dk_hudkit.c),
# hosted on nv2a_gl's SDL window and GL ES context by encore_menu_gl.cpp
# with Dear ImGui's own OpenGL 3 backend. Added from the top level when
# NV2A_GL_ENCORE_MENU is on (src/nv2a_gl/CMakeLists.txt).
#
# ImGui is third_party/imgui (core and backend from the same release),
# not the copy under ../imgui, which the Switch's deko3d build keeps.

set(_imgui ${CMAKE_CURRENT_SOURCE_DIR}/../../../third_party/imgui)
add_library(xbox_encore_menu STATIC
    encore_menu_gl.cpp
    ../nv2a_dk_menu.c
    ../nv2a_dk_menu_imgui.cpp
    ../nv2a_dk_menu_skin.cpp
    ../dk_phone_imgui.cpp
    ../dk_phone.c
    ../dk_phone_lcd.c
    ../dk_phone_map.c
    ../dk_phone_tag.c
    ../dk_phone_packs.c
    ../dk_hudkit.c
    ${_imgui}/imgui.cpp ${_imgui}/imgui_draw.cpp
    ${_imgui}/imgui_tables.cpp ${_imgui}/imgui_widgets.cpp
    ${_imgui}/backends/imgui_impl_opengl3.cpp)
set_target_properties(xbox_encore_menu PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_include_directories(xbox_encore_menu PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(xbox_encore_menu PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/.. ${_imgui} ${_imgui}/backends
    ${CMAKE_CURRENT_SOURCE_DIR}/../../platform)
set_source_files_properties(
    ${_imgui}/imgui.cpp ${_imgui}/imgui_draw.cpp ${_imgui}/imgui_tables.cpp
    ${_imgui}/imgui_widgets.cpp ${_imgui}/backends/imgui_impl_opengl3.cpp
    PROPERTIES COMPILE_OPTIONS "-w")
target_compile_definitions(xbox_encore_menu PUBLIC
    XBOXRECOMP_MENU=1 XBOXRECOMP_DK_MENU=1 XBOXRECOMP_ENCORE_MENU=1)
target_compile_definitions(xbox_encore_menu PRIVATE
    IMGUI_DISABLE_DEMO_WINDOWS IMGUI_DISABLE_DEBUG_TOOLS
    IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS IMGUI_IMPL_OPENGL_ES3
    # The achievements page is up to 80,000 vertices in one list, and
    # the GL ES backend has no vertex offsets to reach past 65,536 with
    # 16-bit indices. Every ImGui source is in this target.
    ImDrawIdx=ImU32)
find_package(SDL2 REQUIRED)
target_include_directories(xbox_encore_menu PRIVATE ${SDL2_INCLUDE_DIRS})
target_link_libraries(xbox_encore_menu PRIVATE SDL2::SDL2 GLESv3)
target_compile_options(xbox_encore_menu PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti> -O2)

# The achievements inlay card's header lives with the port;
# the renderer includes it for the composite.
target_include_directories(xbox_encore_menu PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../../port)

# The Encore phone's pictures, taken in by the assembler from phone/*.eph.
file(GLOB _phone_art CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../phone/*.eph)
set_source_files_properties(../dk_phone_packs.c PROPERTIES
    COMPILE_DEFINITIONS "PHONE_ART_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../phone\""
    OBJECT_DEPENDS "${_phone_art}")
