#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
g++ -std=c++17 -Itests/mock_sdk -fsyntax-only looper.cpp workstation_io.cpp synth_app.cpp
g++ -std=c++17 -Itests/mock_sdk -fsyntax-only tests/font_selection_compile_test.cc
echo 'PASS: syntax only against mock SDK; not ESP32 target compile.'
