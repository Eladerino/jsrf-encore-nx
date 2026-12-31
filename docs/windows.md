# Building the Windows engine

The Windows engine builds in WSL with the llvm-mingw toolchain:

    tools/windows/build.sh [build-dir]

The script configures and builds `jsrf_recomp.exe` in the build dir
(default `../build-winfront-encore-win` beside the repo). It installs
nothing; copy the exe into the install's `engine` folder by hand.

One flag in that script is load-bearing. The Encore front-end (the
settings menu, the Deck HUD and the Phone) is the CMake option
`NV2A_GL_ENCORE_MENU`. Its default is ON only for Android; on Windows a
configure that does not name it builds a plain recomp with none of the
Encore layer compiled in, and the game still runs, so the loss is easy
to miss. The vc262 Windows build shipped that way on Dec 27, 2026. The
script passes `-DNV2A_GL_ENCORE_MENU=ON` and `-DNV2A_GL_MENU=OFF` (the
two are mutually exclusive) on the command line every time, so the
choice never rides on what a build dir's cache happens to hold. A build
is only good if the configure prints "nv2a_gl: JSRF Encore settings
menu on".
