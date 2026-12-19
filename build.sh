#!/usr/bin/env bash
# Builds NVDestruction.dll with the mingw-w64 i686 cross-compiler (Linux: apt install g++-mingw-w64-i686; macOS: brew
# install mingw-w64). Output: build/NVDestruction.dll. Host tests (any C++17 compiler): tests/run.sh
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
i686-w64-mingw32-g++ -std=c++17 -O2 -msse2 -mfpmath=sse -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -shared -static \
  -static-libgcc -static-libstdc++ -Wl,--kill-at -s -o build/NVDestruction.dll nvdestruction.cpp
i686-w64-mingw32-objdump -p build/NVDestruction.dll | grep -E 'NVSEPlugin_(Query|Load)'
ls -la build/NVDestruction.dll
