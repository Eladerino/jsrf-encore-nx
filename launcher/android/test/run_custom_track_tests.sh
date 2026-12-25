#!/bin/sh
# The custom tracks tests (CustomTracks, SongNames, TrackImport,
# AdxDecoder): plain Java, no Android SDK. JUNIT is a class path with
# JUnit 4 and Hamcrest, e.g. JUNIT=junit-4.13.2.jar:hamcrest-core-1.3.jar
set -e
export LC_ALL=C.UTF-8      # file names in Japanese, in one test
cd "$(dirname "$0")/../../.."   # the worktree root
: "${JUNIT:?set JUNIT to the JUnit 4 and Hamcrest jars}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
P=io/github/eladerino/jsrfencore
J=launcher/android/java/$P
T=launcher/android/test/$P
javac -encoding UTF-8 -Xlint:all,-options -source 11 -target 11 -cp "$JUNIT" -d "$OUT" \
    $J/CustomTracks.java $J/SongNames.java $J/TrackImport.java $J/AdxDecoder.java \
    $T/CustomTracksTest.java $T/SongNamesTest.java $T/TrackImportTest.java $T/AdxDecoderTest.java
C=io.github.eladerino.jsrfencore
java -Djsrf.root=. -cp "$OUT:$JUNIT" org.junit.runner.JUnitCore \
    $C.CustomTracksTest $C.SongNamesTest $C.TrackImportTest $C.AdxDecoderTest
