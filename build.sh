#!/bin/sh
set -eu

cmake -S . -B build -G Ninja
cmake --build build --parallel
ctest --test-dir build --output-on-failure
