cmake_minimum_required(VERSION 3.20)

# JSRF Unleashed -- the game, built from this repository.
#
# The generated code is not in the repository (it is derived from the game's
# executable): produce it from your own default.xbe with the pipeline in
# tools/recomp, into port/recomp/gen (the folder .gitignore keeps out of git),
# or point JSRF_GEN_DIR at a folder named recomp/gen elsewhere. Then:
#
#   cmake -S port -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
#
# On Linux add -DNV2A_GL_CONTEXT=sdl (a window, sound and pads through SDL2);
# the Mac uses its own frameworks by default.
#
# The version is the release tag this tree is at (git describe: "0.1.2", or
# "0.1.2-3-gabc1234-dirty" between releases); a tree without its git history
# (an export) passes it with -DJSRF_VERSION=. The engine prints it on its
# first line and answers --version; the launchers take it from there.

# The Mac build is Apple Silicon only. Said before project(), so that a cmake
# running under Rosetta (an Intel Homebrew's) does not quietly build x86_64.
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "Mac architecture" FORCE)
endif()

project(jsrf_recomp C)

# The OpenGL in-game menu (src/menu) is the tree's only C++: Dear ImGui and
# its SDL/OpenGL back ends. The Deko3D Switch menu is native C in nv2a_dk.
# Keep C++ enabled here for builds which include the ImGui menu.
enable_language(CXX)

# Nintendo Switch (devkitPro toolchain), as in the runtime's CMakeLists.
if(CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    set(SWITCH TRUE)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_compile_definitions(
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

# Two diagnostics the generated code can carry at every call site.
# RECOMP_ABI_CHECK compares ebx, esi and edi around every call (and with
# RECOMP_ABI_RESTORE=1 at run time puts them back); RECOMP_ICALL_FEEDBACK
# records each indirect call's targets for tools/recomp (icall_targets.dump at
# exit). Compiled in, they cost code at every call whether or not anything
# turns them on at run time: spriteice's JSRF-PC measured 46.0 MB of code with
# them and 36.2 MB without. So a Debug build carries them and any other build
# does not, unless asked for here (-DJSRF_ABI_CHECK=ON, -DJSRF_ICALL_FEEDBACK=ON).
# Changing either recompiles every generated file.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_jsrf_diagnostics ON)
else()
    set(_jsrf_diagnostics OFF)
endif()
option(JSRF_ABI_CHECK "Check callee-saved registers around every call" ${_jsrf_diagnostics})
option(JSRF_ICALL_FEEDBACK "Record indirect-call targets for tools/recomp" ${_jsrf_diagnostics})
if(JSRF_ABI_CHECK)
    add_compile_definitions(RECOMP_ABI_CHECK)
endif()
if(JSRF_ICALL_FEEDBACK)
    add_compile_definitions(RECOMP_ICALL_FEEDBACK)
endif()
option(JSRF_HUD_CENSUS "B1 census + W1 watch logging instruments" OFF)
if(JSRF_HUD_CENSUS)
    add_compile_definitions(JSRF_HUD_CENSUS)
endif()

get_filename_component(JSRF_REPO "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

set(JSRF_GEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/recomp/gen" CACHE PATH
    "The generated code: a folder named recomp/gen")
if(NOT EXISTS "${JSRF_GEN_DIR}/recomp_types.h")
    message(FATAL_ERROR "No generated code in ${JSRF_GEN_DIR}. Generate it from your "
                        "own default.xbe with tools/recomp (see docs/GETTING_STARTED.md), "
                        "or set JSRF_GEN_DIR.")
endif()
# recomp_manual.c includes "recomp/gen/recomp_types.h": the folder two
# levels above the generated code goes on the include path.
get_filename_component(JSRF_GEN_ROOT "${JSRF_GEN_DIR}/../.." ABSOLUTE)

set(JSRF_VERSION "" CACHE STRING "Version (default: git describe)")
if(NOT JSRF_VERSION)
    find_package(Git QUIET)
    if(GIT_FOUND)
        execute_process(COMMAND "${GIT_EXECUTABLE}" describe --tags --match "v[0-9]*" --dirty
                        WORKING_DIRECTORY "${JSRF_REPO}"
                        OUTPUT_VARIABLE _jsrf_describe OUTPUT_STRIP_TRAILING_WHITESPACE
                        ERROR_QUIET RESULT_VARIABLE _jsrf_describe_rc)
        if(_jsrf_describe_rc EQUAL 0)
            string(REGEX REPLACE "^v" "" JSRF_VERSION "${_jsrf_describe}")
        endif()
    endif()
endif()
if(NOT JSRF_VERSION)
    set(JSRF_VERSION "dev")
endif()
message(STATUS "JSRF Unleashed version: ${JSRF_VERSION}")

# Build stamp for the log's first line (the stamp Shadow-nx's stamp.cmake
# writes, in JSRF's own terms): the UTC build date/time and the short
# commit hash, printed at startup beside the version so a submitted log
# ties to a commit. The date makes every build's stamp unique, so a
# rebuild of the same commit will not hash-match an earlier NRO -- the
# stamp string, not the NRO hash, is the identity to compare.
string(TIMESTAMP JSRF_BUILD_DATE "%Y-%m-%dT%H:%M:%SZ" UTC)
set(JSRF_BUILD_COMMIT "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
                    WORKING_DIRECTORY "${JSRF_REPO}"
                    OUTPUT_VARIABLE _jsrf_commit OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET RESULT_VARIABLE _jsrf_commit_rc)
    if(_jsrf_commit_rc EQUAL 0 AND _jsrf_commit)
        set(JSRF_BUILD_COMMIT "${_jsrf_commit}")
        execute_process(COMMAND "${GIT_EXECUTABLE}" status --porcelain --untracked-files=no
                        WORKING_DIRECTORY "${JSRF_REPO}"
                        OUTPUT_VARIABLE _jsrf_dirty OUTPUT_STRIP_TRAILING_WHITESPACE
                        ERROR_QUIET)
        if(_jsrf_dirty)
            string(APPEND JSRF_BUILD_COMMIT "-dirty")
        endif()
    endif()
endif()
message(STATUS "JSRF build stamp: ${JSRF_BUILD_DATE}, commit ${JSRF_BUILD_COMMIT}")

# Windows (MinGW): the runtime's OpenGL / SDL2 host layers, as on Linux and the
# Mac, rather than its Direct3D 11 ones -- the title draws through its own D3D
# and the pushbuffer, which is what nv2a_gl renders everywhere else.
if(WIN32)
    set(XBOXRECOMP_WIN_GL ON)
    add_compile_definitions(XBOXRECOMP_WIN_GL=1)
endif()

# Android: plain char is signed on x86 and on Apple's arm64, everywhere this
# has run so far; the Arm ABI that Android follows makes it unsigned. Signed,
# as it was tested.
if(ANDROID OR SWITCH)
    add_compile_options(-fsigned-char)
endif()

# Switch: thread-local variables through TPIDR_EL0 rather than libnx's soft
# thread pointer. The guest registers are __thread, and the soft one is a
# function call on every access (switch/jsrf_switch.c, JSRF_TP_EL0). Set
# before the runtime's subdirectories so its libraries get it too (the first
# build gave it to the generated code only, and xbox_GuestCpuPreempt's
# thread-locals still went through the call). libnx, SDL and Mesa keep
# -mtp=soft, and the same pointer serves both. JSRF_SOFT_TP=ON goes back.
set(JSRF_TP_EL0 OFF)
if(SWITCH)
    option(JSRF_SOFT_TP "Switch: keep libnx's soft thread pointer" OFF)
    if(NOT JSRF_SOFT_TP)
        include(CheckCCompilerFlag)
        set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
        check_c_compiler_flag(-mtp=tpidr_el0 JSRF_HAVE_MTP_EL0)
        unset(CMAKE_TRY_COMPILE_TARGET_TYPE)
        if(JSRF_HAVE_MTP_EL0)
            set(JSRF_TP_EL0 ON)
            add_compile_options(-mtp=tpidr_el0)
            add_compile_definitions(JSRF_TP_EL0=1)
        else()
            message(STATUS "Switch: compiler has no -mtp=tpidr_el0; soft thread pointer")
        endif()
    endif()
endif()
# Fast guest memory in the generated code (templates/runtime/recomp_types.h,
# RECOMP_FAST_MEM): on by default on the Switch, JSRF_SLOW_MEM=ON for the
# old code generation, to compare.
if(SWITCH)
    option(JSRF_SLOW_MEM "Switch: generated code without the fast guest memory path" OFF)
    if(JSRF_SLOW_MEM)
        add_compile_definitions(RECOMP_NO_FAST_MEM=1)
    endif()
endif()

# What the compiler is told, in the build output: the generated code is most
# of the frame, and its optimisation flags come from the toolchain file.
string(TOUPPER "${CMAKE_BUILD_TYPE}" JSRF_BT)
message(STATUS "C flags: ${CMAKE_C_FLAGS} | ${CMAKE_BUILD_TYPE}: ${CMAKE_C_FLAGS_${JSRF_BT}}")
# JSRF_GEN_OPT: options for the generated code only, after the flags above,
# so a later -O wins: -O3 to try the compiler's wider inlining and
# vectorising on the game's own code (devkitPro's Release is -O2). Empty by
# default, and tools/switch/build.sh sets it each time from the environment
# so a value never lingers in the cache from an earlier build.
set(JSRF_GEN_OPT "" CACHE STRING "Compile options added for the generated code (e.g. -O3)")
if(JSRF_GEN_OPT)
    message(STATUS "generated code: the flags above, then ${JSRF_GEN_OPT} (JSRF_GEN_OPT)")
else()
    message(STATUS "generated code: the flags above only (JSRF_GEN_OPT unset)")
endif()

# JSRF_GEN_OPT_O3_TUS: generated TUs raised to -O3 over the JSRF_GEN_OPT
# base. The Switch default raises every generated TU except recomp_0008:
# recomp_0008 is the sole carrier TU of the -O3 dual-access-path crash
# (the campaign bisect record, Phase 3, proven in both directions), so
# it stays at the -O2 base -- belt-and-suspenders behind the structural
# fix, at zero measured cost. tools/switch/build.sh forwards the list
# on every build so no value lingers in the cache from an earlier one.
if(SWITCH)
    set(JSRF_GEN_OPT_O3_TUS_DEFAULT "recomp_0000 recomp_0001 recomp_0002 recomp_0003 recomp_0004 recomp_0005 recomp_0006 recomp_0007 recomp_0009 recomp_dispatch recomp_stubs_unresolved recomp_tables_none")
else()
    set(JSRF_GEN_OPT_O3_TUS_DEFAULT "")
endif()
set(JSRF_GEN_OPT_O3_TUS "${JSRF_GEN_OPT_O3_TUS_DEFAULT}" CACHE STRING
    "Generated TUs additionally compiled -O3 over JSRF_GEN_OPT")
set(JSRF_GEN_OPT_O3_TUS_LIST "${JSRF_GEN_OPT_O3_TUS}")
string(REPLACE ";" " " JSRF_GEN_OPT_O3_TUS_LIST "${JSRF_GEN_OPT_O3_TUS_LIST}")
separate_arguments(JSRF_GEN_OPT_O3_TUS_LIST NATIVE_COMMAND "${JSRF_GEN_OPT_O3_TUS_LIST}")

# JSRF_GUEST_REGS (FIX2): the guest integer register file as AArch64
# global register variables -- templates/runtime/recomp_guest_regs.h,
# force-included ahead of the guest-code TUs, with
# src/kernel/recomp_guest_regs.c as the call seam. Defaults ON for
# Switch builds, OFF elsewhere; with it OFF every change it gates is
# inert and the register file is the shipped thread-local one.
if(SWITCH)
    set(JSRF_GUEST_REGS_DEFAULT ON)
else()
    set(JSRF_GUEST_REGS_DEFAULT OFF)
endif()
set(JSRF_GUEST_REGS ${JSRF_GUEST_REGS_DEFAULT} CACHE BOOL
    "Guest registers as AArch64 global register variables (FIX2)")

# RECOMP_REGS_BLOCK: the guest register file as ONE thread-local block
# (src/kernel/recomp_regs_block.h) instead of a thread-local variable
# per register. On Android every per-register variable is a separate
# TLS symbol reached through a descriptor call -- 61,830 descriptor
# call sites in the 0.2.29 engine objects -- while the block's fields
# are reached at fixed offsets from one descriptor resolution. Default
# ON for Android, OFF everywhere else: the Switch answers the same
# cost with JSRF_GUEST_REGS above, and desktop builds keep the shipped
# per-variable shape. The definition is only ever added for Android,
# so a forced-on cache value cannot leak into another platform.
if(ANDROID)
    set(RECOMP_REGS_BLOCK_DEFAULT ON)
else()
    set(RECOMP_REGS_BLOCK_DEFAULT OFF)
endif()
set(RECOMP_REGS_BLOCK ${RECOMP_REGS_BLOCK_DEFAULT} CACHE BOOL
    "Guest registers in one thread-local block (Android)")
# The block and JSRF_GUEST_REGS are two answers to the same cost and
# cannot be combined: every header, extern and definition in the tree
# tests RECOMP_REGS_BLOCK alone (the two block include sites used to
# also test !JSRF_GUEST_REGS_IN_CPU, which left the definition site
# disagreeing with them -- Review 2, finding 2). Refuse the pair here
# so the one condition holds everywhere.
if(ANDROID AND RECOMP_REGS_BLOCK AND JSRF_GUEST_REGS)
    message(FATAL_ERROR
        "RECOMP_REGS_BLOCK and JSRF_GUEST_REGS cannot be combined; turn one off.")
endif()
if(ANDROID AND RECOMP_REGS_BLOCK)
    add_compile_definitions(RECOMP_REGS_BLOCK=1)
endif()

# JSRF_PGO_GENERATE / JSRF_PGO_USE (gen-PGO campaign): instrument the
# generated TUs with -fprofile-generate, or rebuild them against a
# collected profile with -fprofile-use. Mutually exclusive. Host TUs
# are never instrumented. The run's DESC gains " PGO[gen]".
option(JSRF_PGO_GENERATE "Instrument the generated TUs for profile collection" OFF)
option(JSRF_PGO_USE "Build the generated TUs against a collected profile" OFF)
if(JSRF_PGO_GENERATE AND JSRF_PGO_USE)
    message(FATAL_ERROR "JSRF_PGO_GENERATE and JSRF_PGO_USE are mutually exclusive")
endif()
if(JSRF_PGO_GENERATE)
    # The training build's own surfaces key off the same macro the
    # start call in switch/jsrf_switch.c compiles with: the menu's
    # RECORD PGO PROFILE row is the one that needs it beyond the
    # glue. This file is the build's top level and the runtime is
    # added below, so defining it here puts it on every TU of the
    # training build and on nothing else: OFF and USE builds define
    # nothing.
    add_compile_definitions(JSRF_PGO_GENERATE=1)
endif()

# The runtime: everything in this repository outside port/ and launcher/.
add_subdirectory("${JSRF_REPO}" "${CMAKE_BINARY_DIR}/xboxrecomp")

file(GLOB JSRF_GEN_SOURCES CONFIGURE_DEPENDS "${JSRF_GEN_DIR}/*.c")

# recomp_manual.c wraps some generated functions: it declares the generated
# body as sub_X_gen ("extern void sub_X_gen(void);") and defines sub_X itself.
# tools/recomp names such a body sub_X_gen when it generates the code; code
# generated before a wrap was added still calls it sub_X. A generated file
# like that is compiled from a copy in the build folder with the body renamed,
# so older generated code -- the release builds' included -- needs no editing
# by hand. Files that need nothing are compiled where they are.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/recomp_manual.c" _jsrf_wrap_lines
     REGEX "^extern void sub_[0-9A-Fa-f]+_gen\\(void\\);")
# The music library's real lock (adx_lock.c) wraps a dozen more, and a build
# may leave it out. A file of generated code with a wrap in it is compiled
# under another name (below), and a recorded speed profile belongs to the
# name: on the Switch, whose profile was recorded without these, they would
# cost the files they are in their profile and stop the release gate. So it
# is off there until a trainer has been recorded with it on. Every build has
# the guest lock's own rules for the same trouble either way.
if(SWITCH)
    set(_jsrf_adx_default OFF)
else()
    set(_jsrf_adx_default ON)
endif()
option(JSRF_ADX_LOCK "A real lock under the game's music library" ${_jsrf_adx_default})
set(_jsrf_adx_defs "")
set(_jsrf_adx_wraps "")
if(JSRF_ADX_LOCK)
    set(_jsrf_adx_defs JSRF_ADX_LOCK=1)
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/adx_lock.c" _jsrf_adx_lines
         REGEX "^extern void sub_[0-9A-Fa-f]+_gen\\(void\\);")
    foreach(_l IN LISTS _jsrf_adx_lines)
        string(REGEX REPLACE "^extern void (sub_[0-9A-Fa-f]+)_gen\\(void\\);.*$" "\\1" _n "${_l}")
        list(APPEND _jsrf_adx_wraps "${_n}")
    endforeach()
endif()
# The pair round each buffer operation (0x001434D0, 0x001434F0) is so small
# that tools/regen/jsrf_inline_leaves.py copies it into its callers, where no
# wrap of the pair is reached. Regenerating without the copies would change
# every build's generated code, so the functions that hold a copy are wrapped
# instead: each takes the lock for as long as it runs, which covers the pair
# and nests with everything else. Their names come from the generated code
# itself, and the wraps from here (adx_buffer_wraps.c in the build folder).
set(_jsrf_adx_holders "")
if(JSRF_ADX_LOCK)
    foreach(_src IN LISTS JSRF_GEN_SOURCES)
        file(READ "${_src}" _rest)
        foreach(_n sub_001434D0 sub_001434F0)
            set(_txt "${_rest}")
            string(FIND "${_txt}" "/* ${_n} inlined */" _at)
            while(NOT _at EQUAL -1)
                string(SUBSTRING "${_txt}" 0 ${_at} _head)
                string(FIND "${_head}" "\nvoid sub_" _fn REVERSE)
                if(NOT _fn EQUAL -1)
                    math(EXPR _fn "${_fn} + 6")     # past the newline and "void "
                    string(SUBSTRING "${_head}" ${_fn} 12 _fn)
                    list(APPEND _jsrf_adx_holders "${_fn}")
                    # On to the function after it: one copy is enough.
                    string(SUBSTRING "${_txt}" ${_at} -1 _txt)
                    string(FIND "${_txt}" "\nvoid sub_" _at)
                    if(_at EQUAL -1)
                        break()
                    endif()
                else()
                    math(EXPR _at "${_at} + 1")
                endif()
                string(SUBSTRING "${_txt}" ${_at} -1 _txt)
                string(FIND "${_txt}" "/* ${_n} inlined */" _at)
            endwhile()
        endforeach()
        unset(_rest)
        unset(_txt)
        unset(_head)
    endforeach()
    list(REMOVE_DUPLICATES _jsrf_adx_holders)
endif()
set(_jsrf_adx_found "")
set(_jsrf_adx_inlined "")
set(_jsrf_wraps "")
foreach(_l IN LISTS _jsrf_wrap_lines)
    string(REGEX REPLACE "^extern void (sub_[0-9A-Fa-f]+)_gen\\(void\\);.*$" "\\1" _n "${_l}")
    list(APPEND _jsrf_wraps "${_n}")
endforeach()
# A holder wrapped by hand already keeps that wrap, and says so further down.
set(_jsrf_adx_left "")
foreach(_n IN LISTS _jsrf_adx_holders)
    if(_n IN_LIST _jsrf_wraps OR _n IN_LIST _jsrf_adx_wraps)
        list(APPEND _jsrf_adx_left "${_n}")
    endif()
endforeach()
if(_jsrf_adx_left)
    list(REMOVE_ITEM _jsrf_adx_holders ${_jsrf_adx_left})
endif()
list(APPEND _jsrf_wraps ${_jsrf_adx_wraps} ${_jsrf_adx_holders})
set(_jsrf_gen_sources "")
foreach(_src IN LISTS JSRF_GEN_SOURCES)
    file(READ "${_src}" _txt)
    set(_renamed "")
    foreach(_n IN LISTS _jsrf_adx_wraps)
        # defined here, under either name, and copied into a caller here
        string(FIND "${_txt}" "\nvoid ${_n}(void)\n" _at)
        string(FIND "${_txt}" "\nvoid ${_n}_gen(void)\n" _at_gen)
        if(NOT _at EQUAL -1 OR NOT _at_gen EQUAL -1)
            list(APPEND _jsrf_adx_found "${_n}")
        endif()
        string(FIND "${_txt}" "/* ${_n} inlined */" _at)
        if(NOT _at EQUAL -1)
            list(APPEND _jsrf_adx_inlined "${_n}")
        endif()
    endforeach()
    foreach(_n IN LISTS _jsrf_wraps)
        string(FIND "${_txt}" "\nvoid ${_n}(void)\n" _at)
        if(NOT _at EQUAL -1)
            string(REPLACE "\nvoid ${_n}(void)\n" "\nvoid ${_n}_gen(void)\n" _txt "${_txt}")
            list(APPEND _renamed "${_n}")
        endif()
    endforeach()
    if(_renamed)
        get_filename_component(_name "${_src}" NAME)
        # The copy is compiled under its own name, from the source
        # tree -- never the generated file's name, and never from
        # the build folder. Both constraints come from the 0.7.2
        # PGO trainers:
        # - GCC hashes every coverage checksum in a TU from the
        #   source path as it is spelled to the compiler. A copy
        #   living in the build folder is spelled with that folder
        #   in its path, so a trainer built in one folder records
        #   data whose checksums no use build in any other folder
        #   can ever match: the v2 trainer's recomp_0004/0006 data
        #   is exactly that, sound data bound to the folder the
        #   trainer happened to be built in. (The plain generated
        #   files are immune only because they live in the tree.)
        #   The copy therefore lives in the tree too, beside the
        #   generated code it derives from, at a path every build
        #   spells the same. Its recomp/gen_wrapped depth also
        #   matches recomp/gen, so the .gcda strip further down
        #   flattens its data file exactly like the others.
        # - Under that flat landing, the copy's data file must not
        #   share the generated file's name either:
        #   recomp_0004_wrapped.gcda is its own file, where
        #   recomp_0004.gcda would read as the plain TU's.
        string(REGEX REPLACE "\\.c$" "_wrapped.c" _wname "${_name}")
        set(_copy "${CMAKE_CURRENT_SOURCE_DIR}/recomp/gen_wrapped/${_wname}")
        file(WRITE "${_copy}.new" "${_txt}")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_copy}.new" "${_copy}")
        file(REMOVE "${_copy}.new")
        list(APPEND _jsrf_gen_sources "${_copy}")
        # The -O3 list further down keys on file names; the copy
        # keeps the original's place in it under its new name.
        get_filename_component(_stem "${_src}" NAME_WE)
        if(_stem IN_LIST JSRF_GEN_OPT_O3_TUS_LIST)
            get_filename_component(_wstem "${_wname}" NAME_WE)
            list(APPEND JSRF_GEN_OPT_O3_TUS_LIST "${_wstem}")
        endif()
        message(STATUS "Generated code: ${_name} compiled as ${_wname} with ${_renamed} renamed _gen (wrapped in recomp_manual.c)")
    else()
        list(APPEND _jsrf_gen_sources "${_src}")
    endif()
    unset(_txt)
endforeach()
set(JSRF_GEN_SOURCES ${_jsrf_gen_sources})
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/recomp_manual.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/adx_lock.c")

# A lock with a way in or a way out missing is worse than none: it is taken
# and never given. So all of it is there, or the build stops and says what is
# not. (The compile checks build with no generated code at all, and find none.)
if(JSRF_ADX_LOCK AND _jsrf_adx_found)
    set(_jsrf_adx_missing ${_jsrf_adx_wraps})
    list(REMOVE_ITEM _jsrf_adx_missing ${_jsrf_adx_found})
    # A jump to itself may not count as a function to the disassembler. The
    # lock works without it; the library only stops for good as it did.
    if("sub_0013F900" IN_LIST _jsrf_adx_missing)
        list(REMOVE_ITEM _jsrf_adx_missing sub_0013F900)
        list(APPEND _jsrf_adx_defs JSRF_ADX_NO_ERROR_STOP=1)
        message(WARNING "Music lock: the generated code has no sub_0013F900, so a buffer the "
                        "library finds inconsistent still stops the music for good.")
    endif()
    if(_jsrf_adx_missing)
        message(FATAL_ERROR "Music lock: the generated code has no ${_jsrf_adx_missing}. "
                            "Build with -DJSRF_ADX_LOCK=OFF and report it.")
    endif()
    # With copies of the pair about, neither half of it is used: a take whose
    # give is a copy would never end. Its holders have the lock instead.
    if("sub_001434D0" IN_LIST _jsrf_adx_inlined OR "sub_001434F0" IN_LIST _jsrf_adx_inlined)
        list(REMOVE_ITEM _jsrf_adx_inlined sub_001434D0 sub_001434F0)
        list(LENGTH _jsrf_adx_holders _n)
        list(APPEND _jsrf_adx_defs JSRF_ADX_BUFFER_INLINED=${_n})
        message(STATUS "Music lock: the buffer lock is inlined in the generated code; "
                       "the ${_n} functions it is in hold the lock: ${_jsrf_adx_holders}")
        if(_jsrf_adx_left)
            list(LENGTH _jsrf_adx_left _n)
            list(APPEND _jsrf_adx_defs JSRF_ADX_BUFFER_LEFT=${_n})      # the game's log says it too
            message(WARNING "Music lock: ${_jsrf_adx_left} has a copy of the buffer lock and a wrap "
                            "of its own, so it does not hold the lock. The turn and the stream "
                            "calls still do. Please report it.")
        endif()
    endif()
    if(_jsrf_adx_inlined)
        list(REMOVE_DUPLICATES _jsrf_adx_inlined)
        message(FATAL_ERROR "Music lock: the generated code has inlined copies of "
                            "${_jsrf_adx_inlined}, which no wrap reaches. "
                            "Build with -DJSRF_ADX_LOCK=OFF and report it.")
    endif()
    message(STATUS "Music lock: a real one, built in (JSRF_ADX_LOCK=0 in options.txt: the library's own)")
elseif(NOT JSRF_ADX_LOCK)
    message(STATUS "Music lock: the library's own (JSRF_ADX_LOCK is off)")
endif()
if(_jsrf_adx_defs)
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/adx_lock.c" APPEND PROPERTY
        COMPILE_DEFINITIONS "${_jsrf_adx_defs}")
endif()
set(JSRF_ADX_BUFFER_WRAPS "")
if(_jsrf_adx_holders)
    set(JSRF_ADX_BUFFER_WRAPS "${CMAKE_CURRENT_BINARY_DIR}/adx_buffer_wraps.c")
    string(CONCAT _txt
           "/* Made by port/CMakeLists.txt: the functions with a copy of the music\n"
           " * library's buffer lock in them (port/adx_lock.c). */\n"
           "int  adx_buffer_enter(void);\nvoid adx_buffer_leave(int took);\n")
    foreach(_n IN LISTS _jsrf_adx_holders)
        string(APPEND _txt "\nextern void ${_n}_gen(void);\nvoid ${_n}(void);\nvoid ${_n}(void)\n{\n"
                           "    int took = adx_buffer_enter();\n    ${_n}_gen();\n"
                           "    adx_buffer_leave(took);\n}\n")
    endforeach()
    file(WRITE "${JSRF_ADX_BUFFER_WRAPS}.new" "${_txt}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${JSRF_ADX_BUFFER_WRAPS}.new" "${JSRF_ADX_BUFFER_WRAPS}")
    file(REMOVE "${JSRF_ADX_BUFFER_WRAPS}.new")
    unset(_txt)
endif()

# The release builds' generated code carries two tables of functions an
# earlier discovery pass missed (recomp_seeded.c, recomp_holes.c; see
# recomp_manual.c). Code generated with today's tools/recomp has neither:
# empty ones stand in, so both kinds of generated code build.
set(JSRF_TABLES_NONE "")
if(NOT EXISTS "${JSRF_GEN_DIR}/recomp_seeded.c")
    list(APPEND JSRF_TABLES_NONE JSRF_NO_SEEDED)
endif()
if(NOT EXISTS "${JSRF_GEN_DIR}/recomp_holes.c")
    list(APPEND JSRF_TABLES_NONE JSRF_NO_HOLES)
endif()
if(JSRF_TABLES_NONE)
    list(APPEND JSRF_GEN_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/recomp_tables_none.c")
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/recomp_tables_none.c"
        PROPERTIES COMPILE_DEFINITIONS "${JSRF_TABLES_NONE}")
endif()
# The generated code always gets the semantic flags first: the lifted
# code assumes x86 semantics -- wrapping overflow, type punning, and a
# rounding at every step (no fused multiply-add). skeammer's build
# established these three; the fp/simd locals passes require the first
# outright, because with values in registers the compiler would
# otherwise fuse a multiply and an add the Xbox rounded separately.
# JSRF_GEN_OPT's options are appended after them when set, so a later
# -O there still wins.
set(JSRF_GEN_SEMANTIC_FLAGS "-ffp-contract=off;-fwrapv;-fno-strict-aliasing")
set(JSRF_GEN_COMPILE_OPTIONS "${JSRF_GEN_SEMANTIC_FLAGS}")
if(JSRF_GEN_OPT)
    separate_arguments(JSRF_GEN_OPT_LIST NATIVE_COMMAND "${JSRF_GEN_OPT}")
    list(APPEND JSRF_GEN_COMPILE_OPTIONS ${JSRF_GEN_OPT_LIST})
endif()
set_source_files_properties(${JSRF_GEN_SOURCES} PROPERTIES COMPILE_OPTIONS "${JSRF_GEN_COMPILE_OPTIONS}")
# And the run's own log says it ([MANUAL] generated code: ..., from
# recomp_manual.c), so a test run's log tells which build it came from.
set(JSRF_GEN_OPT_DESC "${JSRF_GEN_OPT}")
if(JSRF_GEN_OPT_O3_TUS_LIST)
    string(REPLACE ";" "," _jsrf_o3_csv "${JSRF_GEN_OPT_O3_TUS_LIST}")
    set(JSRF_GEN_OPT_DESC "${JSRF_GEN_OPT_DESC} O3[${_jsrf_o3_csv}]")
endif()
if(JSRF_PGO_GENERATE OR JSRF_PGO_USE)
    set(JSRF_GEN_OPT_DESC "${JSRF_GEN_OPT_DESC} PGO[gen]")
endif()
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/recomp_manual.c" APPEND PROPERTY
    COMPILE_DEFINITIONS "JSRF_GEN_OPT_DESC=\"${JSRF_GEN_OPT_DESC}\"")

# JSRF_GEN_OPT_O3_TUS application: -O3 appended after the base options
# for the listed TUs only, so it wins over JSRF_GEN_OPT there and
# nowhere else.
foreach(_src IN LISTS JSRF_GEN_SOURCES)
    get_filename_component(_n "${_src}" NAME_WE)
    if(_n IN_LIST JSRF_GEN_OPT_O3_TUS_LIST)
        set_property(SOURCE "${_src}" APPEND PROPERTY COMPILE_OPTIONS "-O3")
    endif()
endforeach()

# JSRF_GUEST_REGS application: the register declarations force-included
# ahead of everything else in the guest-code TUs, the define beside
# them, appended last so a gen object's recorded options read
# ..., -O3, -include ..., -DJSRF_GUEST_REGS. The runtime TUs under
# src/ carry the same block in their own CMakeLists.
# A file that is called from guest code and calls back into it belongs
# here too, even if it names no guest register: camera_walls.c does, and
# without this the callback overwrites the registers it is using.
if(JSRF_GUEST_REGS)
    set(JSRF_GUEST_REGS_HDR "${JSRF_REPO}/templates/runtime/recomp_guest_regs.h")
    foreach(_src IN LISTS JSRF_GEN_SOURCES)
        set_property(SOURCE "${_src}" APPEND PROPERTY
            COMPILE_OPTIONS "-include;${JSRF_GUEST_REGS_HDR};-DJSRF_GUEST_REGS")
    endforeach()
    set_property(SOURCE
        "${CMAKE_CURRENT_SOURCE_DIR}/recomp_manual.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/draw_behind.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/camera_walls.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/adx_lock.c"
        ${JSRF_ADX_BUFFER_WRAPS}
        "${CMAKE_CURRENT_SOURCE_DIR}/main.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/switch/jsrf_switch.c"
        APPEND PROPERTY
        COMPILE_OPTIONS "-include;${JSRF_GUEST_REGS_HDR};-DJSRF_GUEST_REGS")
endif()

# JSRF_PGO application: the profile flags go on the generated TUs
# only, appended after every other per-TU option (the recorded
# per-object order is ..., -O3, -include ..., -DJSRF_GUEST_REGS,
# -fprofile-generate, ...), and the generate flag on the link.
if(JSRF_PGO_GENERATE OR JSRF_PGO_USE)
    if(JSRF_PGO_GENERATE)
        set(_jsrf_pgo_flag "-fprofile-generate")
    else()
        # -fprofile-correction: the gen TUs execute on multiple worker
        # threads with -fprofile-update=single counters, so harvested
        # counts tear slightly and are not flow-consistent; let GCC
        # repair them instead of rejecting the profile outright.
        # A coverage/checksum mismatch means this profile is not this
        # source: hard error, never a warning to scroll past. Missing
        # profiles are named explicitly; the build-log gate (missing 0,
        # mismatch 0) stays the bar, so a TU with no counters at all is
        # a recorded finding, not a silent pass.
        set(_jsrf_pgo_flag "-fprofile-use;-fprofile-correction;-Wmissing-profile;-Werror=coverage-mismatch")
    endif()
    foreach(_src IN LISTS JSRF_GEN_SOURCES)
        set_property(SOURCE "${_src}" APPEND PROPERTY
            COMPILE_OPTIONS "${_jsrf_pgo_flag};-fno-profile-values;-fprofile-update=single")
    endforeach()
endif()

# The gcda path strip is baked from the build directory's depth, and
# the pgo runtime TU joins the Switch glue whenever this tree builds
# for the console; its start call is gated on JSRF_PGO_GENERATE.
# The strip must leave ONLY the .gcda filename.  devkitA64's libgcov
# creates no directories (its libgcov.a references no mkdir), so a
# remainder with directories in it -- the old design's mirror of the
# build tree under pgo/ -- makes every dump's fopen fail inside a
# folder that was never created, and the recording is silently zero:
# the first 0.7.2 trainer shipped that way and its tester found an
# empty pgo/ folder after a full session.  Flat in <base>/pgo is the
# one landing jsrf_pgo_start guarantees, because it mkdirs that
# folder itself.  The count is the named components of the full
# .gcda directory: the binary dir's (splitting on "/" yields a
# leading empty component, hence the -1) plus the
# CMakeFiles/<target>.dir/recomp/gen tail below it.
string(REPLACE "/" ";" _jsrf_bin_parts "${CMAKE_BINARY_DIR}")
list(LENGTH _jsrf_bin_parts _jsrf_bin_n)
string(REPLACE "/" ";" _jsrf_gcda_tail_parts
    "CMakeFiles/jsrf_recomp.dir/recomp/gen")
list(LENGTH _jsrf_gcda_tail_parts _jsrf_gcda_tail_n)
math(EXPR JSRF_PGO_GCOV_STRIP
    "${_jsrf_bin_n} - 1 + ${_jsrf_gcda_tail_n}")
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/switch/jsrf_pgo.c" APPEND PROPERTY
    COMPILE_DEFINITIONS "JSRF_PGO_GCOV_STRIP=${JSRF_PGO_GCOV_STRIP}")
if(JSRF_PGO_GENERATE)
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/switch/jsrf_switch.c" APPEND PROPERTY
        COMPILE_DEFINITIONS "JSRF_PGO_GENERATE=1")
endif()

if(ANDROID)
    # Android: the engine is libmain.so, which SDL's Java side loads and whose
    # SDL_main it calls (main.c; android/jsrf_android.c sets the scene). The
    # app around it -- launcher/android -- is built by launcher/android/build_apk.sh.
    add_library(jsrf_recomp SHARED
        main.c
        recomp_manual.c
        draw_behind.c
        camera_walls.c
        adx_lock.c
        ${JSRF_ADX_BUFFER_WRAPS}
        cutscene_skip.c
        widescreen_menus.c
        resource_load.c
        xbe_check.c
        rcam_turn.c
        skater_swap.c
        phone_map.c
        phone_tags.c
        grfi_live.c
        android/jsrf_android.c
        ios/xiso.c
        ${JSRF_GEN_SOURCES}
    )
    set_target_properties(jsrf_recomp PROPERTIES OUTPUT_NAME main)
else()
    add_executable(jsrf_recomp
        main.c
        recomp_manual.c
        draw_behind.c
        camera_walls.c
        adx_lock.c
        ${JSRF_ADX_BUFFER_WRAPS}
        cutscene_skip.c
        widescreen_menus.c
        resource_load.c
        xbe_check.c
        rcam_turn.c
        skater_swap.c
        phone_map.c
        phone_tags.c
        grfi_live.c
        ios/xiso.c
        ${JSRF_GEN_SOURCES}
    )
endif()
# The hazard trace (port/hazard_trace.c, for draw_behind=2): the generated
# code built with -DRECOMP_HAZARD_TRACE in JSRF_GEN_OPT calls into it, and
# JSRF_HAZARD_BUILD turns on the two wrappers' and the draw thread's phase
# marks. A build without the flag has neither, and costs nothing.
if(JSRF_GEN_OPT MATCHES "RECOMP_HAZARD_TRACE")
    target_sources(jsrf_recomp PRIVATE hazard_trace.c)
    set_property(SOURCE
        "${CMAKE_CURRENT_SOURCE_DIR}/hazard_trace.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/recomp_manual.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/draw_behind.c"
        APPEND PROPERTY COMPILE_DEFINITIONS JSRF_HAZARD_BUILD=1)
    message(STATUS "Hazard trace: built in (hazard_trace=1 in options.txt records)")
endif()
# The achievements inlay card draws with dk_hudkit, which only links
# where the menu composite does (Android, Switch, or a GL build with
# the Encore menu on); in a plain desktop build its references would
# have no home, so the card joins only those targets.
if(ANDROID OR SWITCH OR NV2A_GL_ENCORE_MENU)
    target_sources(jsrf_recomp PRIVATE ach_card.c)
endif()
# Code the engine calls that only some builds' libraries define.
#
# The phone's map and tag makers (src/nv2a_dk/dk_phone_map.c and
# dk_phone_tag.c) are plain C with no drawing in them, and phone_map.c
# and phone_tags.c above call them in every build. Android's Encore menu
# library and the Switch's deko3d library carry them; any other build
# (the Mac, a plain Linux or Windows build) compiles them here, or its
# link is short of them.
if(NOT (TARGET xbox_encore_menu OR TARGET xbox_nv2a_dk))
    target_sources(jsrf_recomp PRIVATE
        "${JSRF_REPO}/src/nv2a_dk/dk_phone_map.c"
        "${JSRF_REPO}/src/nv2a_dk/dk_phone_tag.c")
endif()
# With no menu library at all, recomp_manual.c's music buttons read the
# menu as shut, rather than naming xbox_MenuIsOpen, which nothing defines.
if(NOT (TARGET xbox_encore_menu OR TARGET xbox_nv2a_dk OR TARGET xbox_menu))
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/recomp_manual.c" APPEND PROPERTY
        COMPILE_DEFINITIONS JSRF_NO_MENU_LIB=1)
endif()
# The menu's hooks, which shared code takes as weak references and calls
# only when they are there (the music shuffle button and draw, the settings read,
# the HUD markers, the menu-pause pad and event service, the menu-open
# check). Their definitions are in the Encore menu (Android and Switch
# only), the SDL window, or SDL's in-game menu, none of which a default
# Mac build has. An ELF link leaves a weak reference that nothing
# defines at zero, so the callers skip it; Mach-O's ld refuses it
# instead. -U lets each one stay undefined: at launch dyld finds none,
# and a weak import it finds nothing for is zero, as on ELF. A build
# that has a definition (a Mac build with NV2A_GL_CONTEXT=sdl has the
# last three) links to it as usual; -U changes nothing for it.
if(APPLE)
    foreach(_hook
            dk_ui_music_shuffle_button dk_ui_music_shuffle_autodraw encore_cfg_get
            hk_marker_reset hk_marker_load_guest hk_marker_load_picture
            menu_pause_host_poll_pad menu_pause_host_pump_events xbox_MenuIsOpen)
        target_link_options(jsrf_recomp PRIVATE "LINKER:-U,_${_hook}")
    endforeach()
endif()
# The shader seed (src/nv2a_gl/nv2a_gl.c, seed_import): the states of the
# shaders the game draws with, collected by playing it, carried in the engine
# as bytes made from port/shader_seed.dat at configure time -- none without it.
# Only rewritten when it changes, so a reconfigure does not rebuild it.
#
# The repository no longer carries a shader_seed.dat: its records are the
# game's own shader programs (vertex microcode and combiner states), so they
# are the game's material, not ours to publish. Anyone can still make one
# from their own play with port/shader_seed.py and drop it here for a local
# build; .gitignore keeps it out of commits. A Deko3D build never reads the
# seed (it builds its shaders from the player's default.xbe; see
# src/kernel/nv2a_host_api_dk.c), so it leaves the bytes out even when the
# file is there.
set(JSRF_SEED_DAT "${CMAKE_CURRENT_SOURCE_DIR}/shader_seed.dat")
set(JSRF_SEED_C "${CMAKE_CURRENT_BINARY_DIR}/shader_seed.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${JSRF_SEED_DAT}")
if(XBOXRECOMP_DEKO3D)
    set(_jsrf_seed_len 0)
    set(_jsrf_seed_bytes "0")
    message(STATUS "Shader seed: none (Deko3D builds its shaders from the XBE)")
elseif(EXISTS "${JSRF_SEED_DAT}")
    file(READ "${JSRF_SEED_DAT}" _jsrf_seed_hex HEX)
    string(LENGTH "${_jsrf_seed_hex}" _jsrf_seed_n)
    math(EXPR _jsrf_seed_len "${_jsrf_seed_n} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _jsrf_seed_bytes "${_jsrf_seed_hex}")
    # 24 bytes a line (CMake's expressions have no {n}: the pattern spelt out)
    string(REPEAT "0x[0-9a-f][0-9a-f]," 24 _jsrf_seed_line)
    string(REGEX REPLACE "(${_jsrf_seed_line})" "\\1\n" _jsrf_seed_bytes "${_jsrf_seed_bytes}")
    message(STATUS "Shader seed: ${_jsrf_seed_len} bytes")
else()
    set(_jsrf_seed_len 0)
    set(_jsrf_seed_bytes "0")
    message(STATUS "Shader seed: none (no port/shader_seed.dat)")
endif()
file(WRITE "${JSRF_SEED_C}.new"
    "/* Made by port/CMakeLists.txt from port/shader_seed.dat. */\n"
    "#include <stddef.h>\n"
    "const unsigned char jsrf_shader_seed[] = {\n${_jsrf_seed_bytes}\n};\n"
    "const size_t jsrf_shader_seed_len = ${_jsrf_seed_len};\n")
configure_file("${JSRF_SEED_C}.new" "${JSRF_SEED_C}" COPYONLY)
target_sources(jsrf_recomp PRIVATE "${JSRF_SEED_C}")

if(IOS)
    # The iPhone / iPad app around the engine (ios/jsrf_ios.m: the window,
    # the controls, the game in Documents; the disc-image unpacker, ios/xiso.c,
    # is in every build -- the Mac and Linux apps use it through the engine). The
    # bundle -- Info.plist, icons, signature -- is put together by
    # launcher/ios/package_ios.sh from this executable.
    target_sources(jsrf_recomp PRIVATE ios/jsrf_ios.m)
    set_source_files_properties(ios/jsrf_ios.m PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    set_target_properties(jsrf_recomp PROPERTIES MACOSX_BUNDLE OFF)
    target_link_libraries(jsrf_recomp PRIVATE
        "-framework UIKit" "-framework GameController" "-framework AVFoundation"
        "-framework Metal" "-framework QuartzCore" "-framework CoreGraphics"
        "-framework Foundation")
endif()
if(SWITCH)
    # The .nro's glue (switch/jsrf_switch.c: SD layout, log, environment,
    # first-launch unpack, 16 MB host thread), and the include for
    # "xiso.h" the unpacker shares with Android, plus src/ for main.c's
    # "platform/switch_backtrace.h".
    target_sources(jsrf_recomp PRIVATE switch/jsrf_switch.c
                                       switch/switch_posix.c
        switch/jsrf_pgo.c)

# The profile flag also goes on the link (see the PGO block above);
# here, after the target exists.
if(JSRF_PGO_GENERATE)
    target_link_options(jsrf_recomp PRIVATE -fprofile-generate)
elseif(JSRF_PGO_USE)
    target_link_options(jsrf_recomp PRIVATE -fprofile-use)
endif()
    if(XBOXRECOMP_DEKO3D)
        target_compile_definitions(jsrf_recomp PRIVATE JSRF_DEKO3D=1)
    endif()
    target_include_directories(jsrf_recomp PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/ios"
        "${JSRF_REPO}/src")
endif()
target_compile_definitions(jsrf_recomp PRIVATE JSRF_VERSION="${JSRF_VERSION}"
                           JSRF_BUILD_DATE="${JSRF_BUILD_DATE}"
                           JSRF_BUILD_COMMIT="${JSRF_BUILD_COMMIT}")
target_link_libraries(jsrf_recomp PRIVATE xboxrecomp)
if(JSRF_TP_EL0)
    # Every thread copies the pointer into TPIDR_EL0 as it starts.
    target_link_options(jsrf_recomp PRIVATE -Wl,--wrap=threadCreate)
endif()
target_include_directories(jsrf_recomp PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${JSRF_GEN_ROOT}"
    "${JSRF_GEN_DIR}"
    "${JSRF_REPO}/include"
    "${JSRF_REPO}/src/nv2a_dk"   # dk_hudkit.h, for ach_card.c
    "${JSRF_REPO}/src/nv2a_gl"   # nv2a_wide.h, for recomp_manual.c's menu marks
)
if(WIN32 AND XBOXRECOMP_WIN_GL)
    # The icon, a manifest (UTF-8 file names, a sharp window on a high-DPI
    # screen) and version information, shared with the launcher
    # (launcher/windows).
    enable_language(RC)
    string(REGEX MATCH "^([0-9]+)[.]([0-9]+)[.]([0-9]+)" _jsrf_v "${JSRF_VERSION}")
    if(_jsrf_v)
        set(_jsrf_vnum "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0")
    else()
        set(_jsrf_vnum "0,0,0,0")
    endif()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/jsrf_version.h"
         "#define JSRF_VER_NUM ${_jsrf_vnum}\n#define JSRF_VER_STR \"${JSRF_VERSION}\"\n")
    target_sources(jsrf_recomp PRIVATE "${JSRF_REPO}/launcher/windows/resources.rc")
    target_include_directories(jsrf_recomp PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    set_source_files_properties("${JSRF_REPO}/launcher/windows/resources.rc" PROPERTIES
        COMPILE_DEFINITIONS "JSRF_ENGINE")
    # An 8 MB stack for the main thread and for the threads the title creates
    # (CreateThread with size 0 takes the image's), as a Linux main thread has:
    # recompiled functions nest as deeply as the guest's calls, and Windows'
    # default is 1 MB.
    find_package(Threads REQUIRED)
    target_link_libraries(jsrf_recomp PRIVATE Threads::Threads winmm dbghelp)
    target_link_options(jsrf_recomp PRIVATE -Wl,--stack,0x800000)
    # The linker map names the function at any jsrf_recomp.exe+offset a crash
    # report prints (kept with a release build, not shipped).
    target_link_options(jsrf_recomp PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/jsrf_recomp.map")
elseif(WIN32)
    target_link_libraries(jsrf_recomp PRIVATE d3d11 dxgi dxguid xinput winmm dbghelp)
elseif(ANDROID)
    # pthreads are in bionic's libc; log and android for the glue.
    target_include_directories(jsrf_recomp PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ios")
    target_link_libraries(jsrf_recomp PRIVATE m dl log android)
    # -Bsymbolic: the game's functions call one another directly rather than
    # through the PLT, as in an executable (nothing ever interposes on them);
    # they stay in the dynamic symbol table, which is what names them in a
    # crash report.
    target_link_options(jsrf_recomp PRIVATE -Wl,--no-undefined -Wl,-Bsymbolic)
elseif(SWITCH)
    # pthreads and the C library are inside libnx/newlib; there is no
    # libdl and no -rdynamic (statically linked .nro). The map file is
    # kept, as on Windows: it is what a crash offset resolves against.
    target_link_libraries(jsrf_recomp PRIVATE m)
    target_link_options(jsrf_recomp PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/jsrf_recomp.map")
else()
    target_link_libraries(jsrf_recomp PRIVATE pthread m dl)
    target_link_options(jsrf_recomp PRIVATE -rdynamic)
endif()
if(SWITCH)
    # devkitPro's Switch.cmake turns the linked ELF into the .nro. The
    # NACP generated here is what the homebrew menu shows for it: with
    # none, the tools fall back to their defaults (author "Unknown",
    # version "1.0.0"). The display version is the release's numeric
    # core; JSRF_VERSION itself, suffix and describe tail and all, is
    # what the engine prints in its log and About.
    string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" JSRF_DISPLAY_VERSION "${JSRF_VERSION}")
    if(NOT JSRF_DISPLAY_VERSION)
        set(JSRF_DISPLAY_VERSION "0.1.0")
    endif()
    # The data folder every Switch path hangs off (SWITCH_BASE in
    # switch/jsrf_switch.c). The default is the release folder. A
    # build for another folder (a contributor trainer) is seeded
    # with -DJSRF_SWITCH_BASE=sdmc:/switch/<other> on the configure
    # cache, the same way JSRF_ADX_LOCK is seeded. Only a build for
    # the default folder gets JSRF_SWITCH_BASE_DEFAULT, which is
    # what lets the one-time move of the pre-rename jsrf-unleashed
    # folder run: a build pointed anywhere else compiles that move
    # out, so it can never rename a player's old saves into its
    # own folder.
    set(JSRF_SWITCH_BASE "sdmc:/switch/jsrf-encore" CACHE STRING
        "Switch data folder (sdmc: path)")
    target_compile_definitions(jsrf_recomp PRIVATE
        SWITCH_BASE="${JSRF_SWITCH_BASE}")
    if(JSRF_SWITCH_BASE STREQUAL "sdmc:/switch/jsrf-encore")
        target_compile_definitions(jsrf_recomp PRIVATE JSRF_SWITCH_BASE_DEFAULT=1)
    endif()
    message(STATUS "Switch data folder: ${JSRF_SWITCH_BASE}")
    # Two of the paths live in the vendored targets (the kernel's
    # dir-handle file, the deko3d pack home and menu skin): the
    # same definition goes on those targets too, or their Switch
    # branches keep the release folder.
    foreach(_jsrf_base_tgt IN ITEMS xbox_kernel xbox_nv2a_dk)
        if(TARGET ${_jsrf_base_tgt})
            target_compile_definitions(${_jsrf_base_tgt} PRIVATE
                SWITCH_BASE="${JSRF_SWITCH_BASE}")
        endif()
    endforeach()
    nx_generate_nacp(
        OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/jsrf_recomp.nacp"
        NAME "JSRF Encore"
        AUTHOR "JSRF Encore contributors"
        VERSION "${JSRF_DISPLAY_VERSION}")
    # The icon is part of the distributed .nro, so it has to be art we
    # own: port/switch/icon.jpg is our own drawing (source in
    # docs/branding/), with nothing taken from the game. The homebrew
    # menu only reads a 256x256 baseline JPEG. JSRF_ICON still swaps
    # in another file for a local build.
    set(JSRF_ICON "${CMAKE_CURRENT_SOURCE_DIR}/switch/icon.jpg" CACHE FILEPATH
        ".nro icon, a 256x256 baseline JPEG")
    if(JSRF_ICON AND EXISTS "${JSRF_ICON}")
        message(STATUS "NRO icon: ${JSRF_ICON}")
        nx_create_nro(jsrf_recomp
            NACP "${CMAKE_CURRENT_BINARY_DIR}/jsrf_recomp.nacp"
            ICON "${JSRF_ICON}")
    else()
        nx_create_nro(jsrf_recomp
            NACP "${CMAKE_CURRENT_BINARY_DIR}/jsrf_recomp.nacp")
    endif()
endif()
if(MSVC)
    target_link_options(jsrf_recomp PRIVATE /LARGEADDRESSAWARE)
    target_compile_options(jsrf_recomp PRIVATE /bigobj)
endif()

# D7 (register pinning for every file): on the Switch the guest registers
# live in w19-w25 and w27 as global register variables, but only the files
# on the FIX2 list know it -- the generated code, the port files named in
# the JSRF_GUEST_REGS block above, and the runtime TUs named in
# src/kernel, src/platform and src/usb. Any other file may keep its own
# values in those registers and lose them when a call chain runs guest
# code: that is the camera-walls crash. So every other Switch translation
# unit -- port, src, the C++ menu and the vendored shader compiler alike --
# is compiled with the eight registers fixed, so the compiler never
# allocates them there at all. The FIX2 list keeps exactly its current
# treatment (its files declare the registers; fixing them there too would
# be a second, conflicting claim). The cost is eight fewer callee-saved
# registers for host code, which lands on the Switch build only: this
# block is gated on SWITCH and on JSRF_GUEST_REGS, and host builds never
# see the flags. Applied here, after every target exists, by walking the
# build's targets and setting the option per source file in the scope of
# the directory that defines the target, so one place covers them all.
if(SWITCH AND JSRF_GUEST_REGS)
    set(JSRF_FIXED_REG_FLAGS
        "-ffixed-x19;-ffixed-x20;-ffixed-x21;-ffixed-x22;-ffixed-x23;-ffixed-x24;-ffixed-x25;-ffixed-x27")
    # The FIX2 list, by absolute path. The generated sources are already
    # absolute (wrapped copies included); recomp_tables_none.c rides in
    # JSRF_GEN_SOURCES when it stands in, so it is covered by the same list.
    set(JSRF_FIX2_SOURCES ${JSRF_GEN_SOURCES})
    list(APPEND JSRF_FIX2_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/recomp_manual.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/camera_walls.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/adx_lock.c"
        ${JSRF_ADX_BUFFER_WRAPS}
        "${CMAKE_CURRENT_SOURCE_DIR}/main.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/switch/jsrf_switch.c"
        "${JSRF_REPO}/src/kernel/kernel_bridge.c"
        "${JSRF_REPO}/src/kernel/xbox_memory_layout.c"
        "${JSRF_REPO}/src/kernel/kernel_rtl.c"
        "${JSRF_REPO}/src/kernel/recomp_trace.c"
        "${JSRF_REPO}/src/kernel/recomp_guest_regs.c"
        "${JSRF_REPO}/src/platform/win32_compat.c"
        "${JSRF_REPO}/src/usb/ohci.c")
    function(jsrf_pin_regs_in_dir _dir)
        get_property(_targets DIRECTORY "${_dir}" PROPERTY BUILDSYSTEM_TARGETS)
        foreach(_t IN LISTS _targets)
            get_target_property(_type "${_t}" TYPE)
            if(_type STREQUAL "INTERFACE_LIBRARY" OR _type STREQUAL "UTILITY")
                continue()
            endif()
            get_target_property(_srcs "${_t}" SOURCES)
            if(NOT _srcs)
                continue()
            endif()
            get_target_property(_sdir "${_t}" SOURCE_DIR)
            foreach(_s IN LISTS _srcs)
                if(_s MATCHES "\\$<")
                    continue()
                endif()
                if(IS_ABSOLUTE "${_s}")
                    set(_abs "${_s}")
                else()
                    set(_abs "${_sdir}/${_s}")
                endif()
                get_filename_component(_abs "${_abs}" ABSOLUTE)
                if(_abs IN_LIST JSRF_FIX2_SOURCES)
                    continue()
                endif()
                get_filename_component(_ext "${_abs}" EXT)
                if(NOT _ext MATCHES "^\\.(c|cc|cpp|cxx|C)$")
                    continue()
                endif()
                get_property(_done GLOBAL PROPERTY JSRF_PINNED_SOURCES)
                set(_key "${_sdir}|${_abs}")
                if(_key IN_LIST _done)
                    continue()
                endif()
                set_property(GLOBAL APPEND PROPERTY JSRF_PINNED_SOURCES "${_key}")
                set_property(SOURCE "${_abs}" DIRECTORY "${_sdir}"
                    APPEND PROPERTY COMPILE_OPTIONS "${JSRF_FIXED_REG_FLAGS}")
            endforeach()
        endforeach()
        get_property(_subs DIRECTORY "${_dir}" PROPERTY SUBDIRECTORIES)
        foreach(_sub IN LISTS _subs)
            jsrf_pin_regs_in_dir("${_sub}")
        endforeach()
    endfunction()
    jsrf_pin_regs_in_dir("${CMAKE_CURRENT_SOURCE_DIR}")
    get_property(_pinned GLOBAL PROPERTY JSRF_PINNED_SOURCES)
    list(LENGTH _pinned _pinned_n)
    message(STATUS "Register pinning (D7): -ffixed-x19..x25,x27 on ${_pinned_n} non-FIX2 Switch TUs")
endif()
