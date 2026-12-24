# Final verification record

## Automated lab verification

The team ran `bash tools/final-check.sh --lab` in WSL. The supplied log was reviewed on 24 December 2026. The script passed its source checks, CMake build, CTest, qmake smoke test and all four xv6 build-and-boot checks. These are results from the supplied log. The log itself does not print a Git commit ID, so it cannot independently establish which checkout produced the run.

Source log: elevator-lab(1).log (retained by the team). SHA-256: `acd3116dea9d5322ccb0ecddfb38bf2dbadaaa45bf3644b716bb441763229ef9`.

The 14 source-only executables were:

```text
Running tests/unit/test_phase2_core.cpp
Running tests/unit/test_phase3_car_controller.cpp
Running tests/unit/test_phase4_dispatcher.cpp
Running tests/unit/test_phase5_energy_maintenance.cpp
Running tests/stress/test_phase7_concurrency_stress.cpp
Running tests/integration/test_phase6_ipc_processes.cpp
Running module1-242731/tests/test_car_process_runtime.cpp
Running module1-242731/tests/test_car_runtime.cpp
Running module2-242686/tests/test_dispatch_cycle.cpp
Running module2-242686/tests/test_fifo_retry.cpp
Running module2-242686/tests/test_retry.cpp
Running module3-242716/tests/test_energy_audit.cpp
Running module3-242716/tests/test_jobs.cpp
Running module3-242716/tests/test_recall_fault.cpp
```

### CTest and Qt

Exact excerpts from the uploaded log:

```text
 1/17 Test  #1: Phase2CoreTests ..................   Passed    0.01 sec
 2/17 Test  #2: Phase3CarControllerTests .........   Passed    3.09 sec
 3/17 Test  #3: Phase4DispatcherTests ............   Passed    0.01 sec
 4/17 Test  #4: Phase5EnergyMaintenanceTests .....   Passed    0.00 sec
 5/17 Test  #5: Phase6IpcProcessesTests ..........   Passed    7.13 sec
 6/17 Test  #6: Phase7ConcurrencyStressTests .....   Passed    0.30 sec
 7/17 Test  #7: Phase8PersistenceTests ...........   Passed    0.06 sec
 8/17 Test  #8: Phase9GuiIntegrationTests ........   Passed    0.93 sec
 9/17 Test  #9: Phase11EndToEndScenariosTests ....   Passed    1.45 sec
10/17 Test #10: test_dispatch_cycle ..............   Passed    0.54 sec
11/17 Test #11: test_retry .......................   Passed    0.01 sec
12/17 Test #12: test_fifo_retry ..................   Passed    3.08 sec
13/17 Test #13: test_energy_audit ................   Passed    0.55 sec
14/17 Test #14: test_jobs ........................   Passed    0.01 sec
15/17 Test #15: test_recall_fault ................   Passed    5.44 sec
16/17 Test #16: Module1CarRuntimeTests ...........   Passed    1.61 sec
17/17 Test #17: Module1CarProcessRuntimeTests ....   Passed    4.44 sec
100% tests passed, 0 tests failed out of 17
Total Test time (real) =  28.66 sec
Qt6 GUI headless verification completed cleanly (exit=0).
```

### xv6 guest console excerpts

The independent X7 patches and the X8 combination were checked against fresh baseline source trees. The console output below retains the recorded guest values and literal newline escapes where they occurred.

```text
xv6 kernel is booting

init: starting sh
$ memtest
setmemlimit syscall test
PASS: invalid limit validation
PASS: memory limit set
PASS: allocation within limit
PASS: memory limit enforced
PASS: lazy growth, first touch and limit enforcement\nPASS: child inherited memory limit
ALL MEMTEST CHECKS PASSED
$ PASS X7_Ahmad_242716_X3_X4.patch

xv6 kernel is booting

init: starting sh
$ tracetest
TRACE pid=3 syscall=settrace number=25 return=0
TRACE pid=3 syscall=getpid number=11 return=3
TRACE pid=3 syscall=fork number=1 return=4
TRACE pid=4 syscall=getpid number=11 return=4
TRACE pid=3 syscall=wait number=3 return=4
TRACE pid=3 syscall=getpid number=11 return=3
TRACE_EXPECT parent=3 child=4\nALL TRACETEST CHECKS PASSED\n$ PASS X7_Jawad_242686_X5_X6.patch

xv6 kernel is booting

init: starting sh
$ weighttest
setprocweight syscall test
PASS: weight validation
weight 40: work 1220590000
weight 10: work 150980000
high/low CPU work ratio x100 = 808
ALL WEIGHTTEST CHECKS PASSED
$ PASS X7_Subhan_242731_X1_X2.patch

xv6 kernel is booting

init: starting sh
$ weighttest
setprocweight syscall test
PASS: weight validation
weight 40: work 1232880000
weight 10: work 149480000
high/low CPU work ratio x100 = 824
ALL WEIGHTTEST CHECKS PASSED
$ memtest
setmemlimit syscall test
PASS: invalid limit validation
PASS: memory limit set
PASS: allocation within limit
PASS: memory limit enforced
PASS: lazy growth, first touch and limit enforcement\nPASS: child inherited memory limit
ALL MEMTEST CHECKS PASSED
$ tracetest
TRACE pid=8 syscall=settrace number=25 return=0
TRACE pid=8 syscall=getpid number=11 return=8
TRACE pid=8 syscall=fork number=1 return=9
TRACE pid=9 syscall=getpid number=11 return=9
TRACE pid=8 syscall=wait number=3 return=9
TRACE pid=8 syscall=getpid number=11 return=8
TRACE_EXPECT parent=8 child=9\nALL TRACETEST CHECKS PASSED\n$ PASS X8_Combined_Xv6.patch
PASS: CMake, CTest, qmake smoke test and xv6 boot checks
```

The historical usys.pl mode warning and linker RWX-segment warnings were present. They did not stop the observed build or boot.

## Visible GUI checks

The team reported successful startup, car motion and final door state, SCAN and LOOK, stop and recovery, automatic dispatch, concurrent hall calls, energy monitoring, faults and maintenance, Banker's algorithm and deadlock detection, group recall, and normal window closure. In the matching three-stop scenario from Floor 1, LOOK travelled 1 → 4 → 7 → 2 (11 floors). SCAN travelled 1 → 4 → 7 → 10 → 2 (17 floors). A car faulted during recall stayed stopped. These observations are team-reported, with some screenshots provided. The desktop executable was in a separate build directory. Its exact revision was not established from the screenshot or log. The automated lab build included the final runtime checks.

The automated SIGINT and child reaping tests passed. The separate shutdown process query returned no matching processes, but its pattern did not include elevator_module_proc. On the final demo build, check the full executable names and the b2_elevator_ipc_* directories after closing the window.

## Submission review

The three module folders contain their own process, IPC, signal, thread, synchronization, algorithm and GUI implementations. The repository contains CMake and qmake project files, a README, the three X7 patches and X8 combined patch, the three syscall test programs, experiments with CSV data and graphs for each module and group recall, and this report. The extra feature uses POSIX process groups and a real-time signal. The course requires each member's own review and work, per-member xv6 setup and live demonstrations, and an instructor-supplied unseen test. The recorded test results do not certify those assessment requirements. The historical combined recall-monitor and car experiment commit remains under Subhan's account; the group should accurately explain its contribution record.
