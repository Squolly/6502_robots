#!/usr/bin/env bash
# Build script - run from MSYS2 UCRT64 shell (or use: bash --login -i -c "./scripts/build.sh")
# Uses UCRT64 cmake, ninja, g++ per .vscode/settings.json and CMakePresets.json
cd "$(dirname "$0")/.."
cmake --build build/ucrt64-debug -j "$@"
