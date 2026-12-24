#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags=(-std=c++17 -O2 -pthread -Iapp -Imodule1-242731 -Imodule2-242686 -Imodule3-242716)
for src in module1*/car_controller/{Elevator,StopScheduler}.cpp module2*/dispatcher/*.cpp module3*/energy*/*.cpp app/synchronization/SyncPrimitives.cpp; do
    g++ "${flags[@]}" -c "$src" -o "$out/$(basename "$src").o"
done
for exp in scan_look fcfs_priority ahmad_resource emergency_recall; do
    g++ "${flags[@]}" "experiments/${exp}_experiment.cpp" "$out"/*.o -o "$out/$exp"
    "$out/$exp"
    if [[ $exp == ahmad_resource ]]; then exp=ahmad_resource_experiment; fi
    python3 "experiments/plot_$exp.py"
done
