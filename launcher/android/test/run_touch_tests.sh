#!/bin/sh
# The touch controls tests (TouchStick, TouchLayout, TouchLook,
# TouchClick): plain Java, no Android SDK. JUNIT is a class path with
# JUnit 4 and Hamcrest, e.g. JUNIT=junit-4.13.2.jar:hamcrest-core-1.3.jar
set -e
cd "$(dirname "$0")/../../.."   # the worktree root
: "${JUNIT:?set JUNIT to the JUnit 4 and Hamcrest jars}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
P=io/github/eladerino/jsrfencore
J=launcher/android/java/$P
T=launcher/android/test/$P
javac -encoding UTF-8 -Xlint:all,-options -source 11 -target 11 -cp "$JUNIT" -d "$OUT" \
    $J/TouchStick.java $J/TouchLayout.java $J/TouchLook.java $J/TouchClick.java \
    $T/TouchStickTest.java $T/TouchLayoutTest.java $T/TouchLookTest.java $T/TouchClickTest.java
C=io.github.eladerino.jsrfencore
java -cp "$OUT:$JUNIT" org.junit.runner.JUnitCore \
    $C.TouchStickTest $C.TouchLayoutTest $C.TouchLookTest $C.TouchClickTest
