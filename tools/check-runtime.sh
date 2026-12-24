#!/usr/bin/env bash
# Linux only. Compile from source without Qt or any previous build cache.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
shopt -s nullglob
flags=(-std=c++17 -pthread -Wall -Wextra -pedantic -Iapp -Imodule1-242731 -Imodule2-242686 -Imodule3-242716)
sources=(app/{ipc,signals,synchronization,threads,processes}/*.cpp module*/{processes,car_controller,dispatcher,energy_maintenance,threads,signals}/*.cpp)
for src in "${sources[@]}"; do
    g++ "${flags[@]}" -c "$src" -o "$out/${src//\//_}.o"
done
g++ -pthread "$out"/*.o -o "$out/elevator_module_proc"
ar rcs "$out/core.a" "$out"/*.o
for src in tests/unit/*.cpp tests/stress/*.cpp tests/integration/test_phase6_ipc_processes.cpp module*/tests/test_*.cpp; do
    echo "Running $src"
    g++ "${flags[@]}" "$src" "$out/core.a" -o "$out/test"
    (cd "$out" && timeout 60 ./test)
done
