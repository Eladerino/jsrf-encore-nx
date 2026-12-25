#!/bin/sh
# S1 host test: compile SaveGuard.java and SaveGuardTest.java with
# javac (JDK 17+) and run the test's main. No Android SDK needed --
# the guard is plain Java over java.io / java.nio.file.
set -e
cd "$(dirname "$0")/../../.."   # the worktree root
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
javac -d "$OUT" \
    launcher/android/java/io/github/eladerino/jsrfencore/SaveGuard.java \
    launcher/android/test/io/github/eladerino/jsrfencore/SaveGuardTest.java
java -cp "$OUT" io.github.eladerino.jsrfencore.SaveGuardTest
