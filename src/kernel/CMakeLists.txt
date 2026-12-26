cmake_minimum_required(VERSION 3.20)

# Xbox Kernel Replacement Layer
# Replaces 147 Xbox kernel imports with Win32 equivalents.
# Memory layout, file I/O, threading, synchronization, crypto, HAL.

set(KERNEL_SOURCES
    kernel_path.c
    kernel_mods.c
    kernel_pool.c
    kernel_rtl.c
    kernel_memory.c
    kernel_file.c
    kernel_mmio.c
    kernel_thread.c
    kernel_sync.c
    kernel_hal.c
    kernel_xbox.c
    kernel_ob.c
    kernel_io.c
    kernel_crypto.c
    kernel_thunks.c
    kernel_bridge.c
    xbox_memory_layout.c
    icall_feedback.c
    recomp_trace.c
    recomp_guest_regs.c
    nv2a_pb_scan.c
    nv2a_rewritten.c
)

if(SWITCH AND XBOXRECOMP_DEKO3D)
    # This executor presents the raw NV2A state and geometry to the Deko3D
    # backend. Keep the existing software / GL executor for every other build.
    list(APPEND KERNEL_SOURCES
        nv2a_pb_exec_dk.c
        nv2a_backend_queue.c
        nv2a_host_api_dk.c
    )
else()
    list(APPEND KERNEL_SOURCES nv2a_pb_exec.c)
endif()

add_library(xbox_kernel STATIC ${KERNEL_SOURCES})

# See src/platform/CMakeLists.txt: resolve src/ relative to this file, not via
# CMAKE_SOURCE_DIR, which is the consuming project's root under add_subdirectory().
get_filename_component(XBOXRECOMP_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

target_include_directories(xbox_kernel PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${XBOXRECOMP_SRC_DIR}
    ${XBOXRECOMP_SRC_DIR}/d3d
)
if(SWITCH AND XBOXRECOMP_DEKO3D)
    target_include_directories(xbox_kernel PUBLIC ${XBOXRECOMP_SRC_DIR}/nv2a_dk)
    target_compile_definitions(xbox_kernel PRIVATE XBOXRECOMP_DEKO3D=1)
else()
    target_include_directories(xbox_kernel PUBLIC ${XBOXRECOMP_SRC_DIR}/nv2a_gl)
endif()

if(WIN32)
    # platform is an INTERFACE target on Windows: it contributes the src/
    # include path that "platform/xbox_winnt.h" resolves against.
    target_link_libraries(xbox_kernel PUBLIC platform kernel32 bcrypt)
    if(XBOXRECOMP_WIN_GL)
        target_link_libraries(xbox_kernel PUBLIC xbox_nv2a_gl)
    endif()
elseif(APPLE OR ANDROID OR SWITCH)
    # The crypto is the portable code in kernel_crypto.c; OpenSSL is not
    # needed (and on an iPhone or an Android phone not there).
    target_link_libraries(xbox_kernel PUBLIC platform)
    if(NOT (SWITCH AND XBOXRECOMP_DEKO3D))
        target_link_libraries(xbox_kernel PUBLIC xbox_nv2a_gl)
    endif()
else()
    # Linux: platform layer (POSIX host primitives) + OpenSSL for crypto.
    find_package(OpenSSL REQUIRED)
    target_link_libraries(xbox_kernel PUBLIC platform OpenSSL::Crypto xbox_nv2a_gl)
endif()

if(MSVC)
    target_compile_options(xbox_kernel PRIVATE /W4 /WX- /O2 /GS- /Gy)
    target_compile_definitions(xbox_kernel PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(xbox_kernel PRIVATE -Wall -Wextra -Wno-unused-parameter -O2)
endif()

target_compile_definitions(xbox_kernel PRIVATE $<$<CONFIG:Debug>:_DEBUG>)

# FIX2 (JSRF_GUEST_REGS): the kernel TUs that run guest code get the
# register declarations force-included, like the generated code does.
if(JSRF_GUEST_REGS)
    set_source_files_properties(kernel_bridge.c xbox_memory_layout.c
        kernel_rtl.c recomp_trace.c recomp_guest_regs.c
        PROPERTIES COMPILE_OPTIONS
        "-include;${CMAKE_CURRENT_SOURCE_DIR}/../../templates/runtime/recomp_guest_regs.h;-DJSRF_GUEST_REGS")
endif()
