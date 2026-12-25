#!/bin/sh
# D11 host test: compile FrameRate.java and FrameRateTest.java with
# javac (JDK 17+) and run the test's main. No Android SDK needed --
# the mode choice is pure maths over plain arrays.
set -e
cd "$(dirname "$0")/../../.."   # the worktree root
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
javac -d "$OUT" \
    launcher/android/java/io/github/eladerino/jsrfencore/FrameRate.java \
    launcher/android/test/io/github/eladerino/jsrfencore/FrameRateTest.java
java -cp "$OUT" io.github.eladerino.jsrfencore.FrameRateTest
