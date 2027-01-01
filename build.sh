#!/usr/bin/env bash
# Builds everything with the MSYS2 UCRT64 toolchain. Usage: ./build.sh [test]
set -euo pipefail
cd "$(dirname "$0")"
export PATH="/c/msys64/ucrt64/bin:$PATH"
mkdir -p bin
flags=(-std=c++20 -O2 -Wall -Wextra -Werror -static -DUNICODE -D_UNICODE)

g++ "${flags[@]}" tests/tests.cpp src/colour.cpp src/sound.cpp src/lamp.cpp -o bin/tests.exe -lhid -lsetupapi -ladvapi32
if [[ "${1:-}" == test ]]; then ./bin/tests.exe; fi

g++ "${flags[@]}" tools/probe.cpp src/lamp.cpp -o bin/probe.exe -lhid -lsetupapi

if [[ -f src/main.cpp ]]; then
    windres res/keyglow.rc -O coff -o bin/keyglow.res
    g++ "${flags[@]}" -s -municode -mwindows src/main.cpp src/engine.cpp src/capture.cpp src/audio.cpp \
        src/colour.cpp src/sound.cpp src/lamp.cpp bin/keyglow.res -o bin/KeyGlow.exe \
        -lhid -lsetupapi -ld3d11 -ldxgi -lole32 -luuid -lgdiplus -ldwmapi -lshell32 -ladvapi32 -lgdi32 -luser32
fi
echo "build ok"
