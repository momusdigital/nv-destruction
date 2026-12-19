#!/usr/bin/env bash
# Host tests (no game): the cutter, the rules, the damage record. Any C++17 compiler.
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
${CXX:-c++} -std=c++17 -O2 -Wall -Wextra -o build/test_core test_core.cpp
./build/test_core
