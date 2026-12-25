#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/gateway"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
exec build/gateway "$@"
