#!/bin/sh
# Builds ig_bounce_test.cpp for the host (g++ -std=c++20, warnings as errors) and runs it; the exit code is the number of
# tests that failed. Usage: run_ig_bounce_test.sh [build folder] (default: $TMPDIR/ig_bounce_test)
set -e
here=$(cd "$(dirname "$0")" && pwd)
build=${1:-${TMPDIR:-/tmp}/ig_bounce_test}
mkdir -p "$build"
g++ -std=c++20 -O1 -Wall -Wextra -Werror "$here/ig_bounce_test.cpp" -o "$build/ig_bounce_test"
"$build/ig_bounce_test"
