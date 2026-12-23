#!/bin/sh
set -eu
out=${1:?Supply a build directory}
mkdir -p "$out"
out=$(cd "$out" && pwd)
cd "$(dirname "$0")"
cxx=${CXX:-x86_64-w64-mingw32-g++}
x86_64-w64-mingw32-windres --preprocessor="$cxx" --preprocessor-arg=-E --preprocessor-arg=-xc --preprocessor-arg=-DRC_INVOKED app.rc -O coff -o "$out/app.o"
"$cxx" -std=c++17 -O2 -Wall -Wextra -DNOMINMAX -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE \
    -municode -mwindows -static -s main.cpp "$out/app.o" -o "$out/AudioDetectionTool.exe" \
    -lmmdevapi -lcomctl32 -lole32 -luuid -lshlwapi -ladvapi32
