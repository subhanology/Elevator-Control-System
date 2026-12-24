# B2 · Elevator Control System

Three cars serve ten floors. The Qt dashboard reads worker telemetry over pipes. The dispatcher, car controller and maintenance service communicate through FIFOs. Signal handlers set flags. Worker loops handle normal state changes.

| Module | Owner | Source | Algorithm comparison | xv6 |
|---|---|---|---|---|
| Car controller | Subhan Iqbal 242731 | module1-242731 | SCAN and LOOK | setprocweight |
| Dispatcher | Jawad Akram 242686 | module2-242686 | FCFS and Priority with aging | settrace |
| Energy and maintenance | Ahmad Goraya 242716 | module3-242716 | Banker safety and deadlock detection | setmemlimit |

## Build and check on Ubuntu or WSL

Use Linux g++, CMake, SQLite development files and Qt 6 development files. Run from the project root. Debug builds keep the test assertions enabled.

```bash
bash tools/check-runtime.sh
cmake -S . -B "$HOME/build-elevator-b2" -DCMAKE_BUILD_TYPE=Debug
cmake --build "$HOME/build-elevator-b2" --parallel 2
QT_QPA_PLATFORM=offscreen ctest --test-dir "$HOME/build-elevator-b2" --output-on-failure
"$HOME/build-elevator-b2/elevator_sim"
```

The first command runs without Qt. The GUI requires a display such as WSLg. Run in a separate demo folder if preserving an existing local data/elevator_system.db. The numbered CTest names follow the original project milestones.

## Demo

1. Select LOOK or SCAN in Car Controller. Check the reported algorithm, worker PIDs, stack sizes and stop lists. Add several cabin destinations.
2. In Dispatcher, send simultaneous hall calls and switch between FCFS and Priority. Observe assignments, waits and completions.
3. In Energy & Maintenance, inject faults in three different cars. Two jobs can hold resource sets at once. Resolve one and observe the queued job advance. Compare safety and detection.
4. With the cars moving, activate Emergency Recall from Dispatcher. Its worker pauses allocations. The car controller signals its process group using SIGRTMIN. Observe each car returning to Floor 1, an injected fault blocking one car and a repair allowing it to finish. Clear recall to resume dispatch.
5. Press Ctrl+C in the launching terminal. Check that workers stop and the supervisor removes its FIFOs.

## Evidence

The experiment inputs, units and limitations are in [METHODS.md](experiments/METHODS.md). Regenerate with `bash tools/reproduce-experiments.sh`. Run in a separate worktree to avoid modifying submitted graphs.

The authoritative kernel submissions are the three X7 files and one X8 file in [submission-patches](xv6-riscv/submission-patches). Older root-level patches are historical. Do not apply submission diffs to this already integrated kernel. Run `bash tools/verify-xv6.sh` from a full clone, then follow [X9](xv6-riscv/submission-patches/X9_Build_Boot_Verification.md) to build, boot and capture actual output. The final report and lab demonstration remain separate deliverables.
