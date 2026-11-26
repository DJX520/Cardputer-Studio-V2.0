#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
build=$(mktemp -d); trap 'rm -rf "$build"' EXIT
flags=(-std=c++17 -Wall -Wextra -pedantic -fsanitize=address,undefined -fno-omit-frame-pointer -no-pie)
g++ "${flags[@]}" radio_core_test.cc -o "$build/radio"
"$build/radio"
g++ "${flags[@]}" stability_core_test.cc ../sequencer.cpp ../scale.cpp -o "$build/stability"
"$build/stability"
g++ "${flags[@]}" workstation_core_test.cc ../sequencer.cpp -o "$build/workstation"
"$build/workstation"
