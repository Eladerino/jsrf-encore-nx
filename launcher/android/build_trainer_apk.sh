#!/bin/bash
#
# The Android training build: the app of build_apk.sh with the
# generated code instrumented for profile collection
# (JSRF_PGO_GENERATE), stamped as its own app so it installs beside
# the normal build instead of replacing it -- its own applicationId
# (AndroidManifest.trainer.xml) and its own name, "JSRF Encore
# (Trainer)". Its icon carries the trainer badge too: the navy T disc
# over the Side B art (icon_trainer.png, the legacy flattening of the
# 432 master in icon_trainer_432.png). The same arguments as
# build_apk.sh; everything trainer-specific is the environment below.
#
# The recording design is the Switch trainer's (port/switch/
# jsrf_pgo.c) on Clang's profile runtime (port/android/jsrf_pgo.c):
# recording is on from boot, the counters are written into the app
# folder's pgo/ once a minute, and the INFO page's RECORD PGO
# PROFILE row writes the last copy. The profile comes back over adb
# from the trainer's own folder:
#   Android/data/io.github.eladerino.jsrfencore.trainer/files/pgo/
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
export JSRF_MANIFEST="$here/AndroidManifest.trainer.xml"
export JSRF_CUSTOM_PACKAGE="io.github.eladerino.jsrfencore"
export JSRF_APP_LABEL="JSRF Encore (Trainer)"
export JSRF_ICON="$here/icon_trainer.png"
export JSRF_PGO_GENERATE=1
exec "$here/build_apk.sh" "$@"
