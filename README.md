# B2 – Intelligent Elevator Control and Management System

University Operating Systems Project (10 Floors, 3 Elevators: A, B, C)

## Team & Module Ownership
- **Subhan Iqbal (242731):** Car Controller (`src/car_controller/`) & `setprocweight` xv6 syscall
- **Ahmad Goraya (242716):** Energy & Maintenance (`src/energy_maintenance/`) & `setmemlimit` xv6 syscall
- **Jawad Akram (242686):** Centralized Dispatcher (`src/dispatcher/`) & `settrace` xv6 syscall

## Progress
- [x] **Phase 1:** C++17 & CMake environment setup
- [x] **Phase 2:** Shared interfaces, elevator state machine, discrete movement, door cycle, capacity handling, stop queues, and unit tests
- [x] **Phase 3:** Car Controller (SCAN & LOOK stop scheduling, POSIX movement/door threads, custom stack attributes, mutexes & semaphores)
- [x] **Phase 4:** Centralized Dispatcher (hall request queue, multi-factor elevator scoring, FCFS & Priority Scheduling with anti-starvation aging)
- [x] **Phase 5:** Energy and Maintenance (configurable estimated energy model, simulated fault restrictions, Banker's Algorithm, Deadlock Detection)
- [x] **Phase 6:** Process Management & IPC (`fork`, `execv`, `waitpid`, unnamed pipes, named FIFOs, POSIX signal handling, coordinated shutdown)
- [x] **Phase 7:** Multithreading & Synchronization Hardening (`PosixMutex`, `PosixSemaphore`, `ReadWriteLock`, `ThreadBarrier`, custom `pthread` stack verification across all 3 modules, 12-thread stress suite)
- [x] **Phase 8:** SQLite3 Persistence & Metrics Logging (7-table schema, WAL mode, parameterized prepared statements, startup state recovery)
- [x] **Phase 9:** Qt6 Desktop Control & Monitoring GUI (`ElevatorShaftWidget`, `MainWindow` live dashboard, fault/recall/Banker/Deadlock controls, SQLite3 integration)
- [x] **Phase 10:** Custom xv6 System Calls (`setprocweight`, `setmemlimit`, `settrace`, `elevtest` user utility, and `apply_to_xv6.sh` installer)
- [x] **Phase 11:** Full System Integration & End-to-End Scenarios (5 end-to-end scenarios covering multi-car dispatch, live algorithm switching, fault/Banker/deadlock recovery, process/signal teardown, and SQLite3 + GUI persistence)
- [ ] **Phase 12:** Final Polish, Packaging & Presentation Readiness

## Build & Run (Ubuntu WSL2)
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure
./build/elevator_sim
