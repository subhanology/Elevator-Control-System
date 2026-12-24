
cmake_minimum_required(VERSION 3.16)
project(ElevatorControlSystem VERSION 0.11.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_compile_definitions(QT_NO_KEYWORDS)
add_compile_options(-Wall -Wextra -pedantic)

find_package(Threads REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

# Core library
add_library(elevator_core STATIC
    module3-242716/processes/EnergyRuntime.cpp
    module2-242686/processes/DispatchRuntime.cpp
    module1-242731/processes/CarRuntime.cpp
    module1-242731/threads/CarWorkerThreads.cpp
    module1-242731/signals/CarSignals.cpp
    # Member 1 - Subhan: Car Controller
    module1-242731/car_controller/Elevator.cpp
    module1-242731/car_controller/StopScheduler.cpp
    module1-242731/car_controller/CarController.cpp

    # Member 2 - Jawad: Dispatcher
    module2-242686/dispatcher/RequestQueue.cpp
    module2-242686/dispatcher/AssignmentEngine.cpp
    module2-242686/dispatcher/Dispatcher.cpp

    # Member 3 - Ahmad: Energy & Maintenance
    module3-242716/energy_maintenance/EnergyMonitor.cpp
    module3-242716/energy_maintenance/BankerAlgorithm.cpp
    module3-242716/energy_maintenance/DeadlockDetector.cpp
    module3-242716/energy_maintenance/MaintenanceManager.cpp

    # Shared application components
    app/ipc/PipeChannel.cpp
    app/ipc/NamedFifo.cpp
    app/signals/SignalHandler.cpp
    app/processes/Supervisor.cpp
    app/synchronization/SyncPrimitives.cpp
    app/threads/ManagedPthread.cpp
    app/persistence/DatabaseManager.cpp
    app/gui/ElevatorShaftWidget.cpp
    module1-242731/gui/CarControllerPanel.cpp
    module2-242686/gui/DispatcherPanel.cpp
    module3-242716/gui/EnergyPanel.cpp
    app/gui/MainWindow.cpp
)

target_include_directories(elevator_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/app
    ${CMAKE_CURRENT_SOURCE_DIR}/module1-242731
    ${CMAKE_CURRENT_SOURCE_DIR}/module2-242686
    ${CMAKE_CURRENT_SOURCE_DIR}/module3-242716
)

target_link_libraries(elevator_core PUBLIC
    Threads::Threads
    SQLite::SQLite3
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)

# Module process executable
add_executable(elevator_module_proc
    app/processes/module_main.cpp
)

target_link_libraries(elevator_module_proc PRIVATE elevator_core)

# Main application
add_executable(elevator_sim
    main.cpp
)

target_link_libraries(elevator_sim PRIVATE elevator_core)
add_dependencies(elevator_sim elevator_module_proc)
# SCAN vs LOOK performance experiment
add_executable(scan_look_experiment
    experiments/scan_look_experiment.cpp
)

target_link_libraries(scan_look_experiment PRIVATE elevator_core)

# FCFS vs Priority scheduling performance experiment
add_executable(fcfs_priority_experiment
    experiments/fcfs_priority_experiment.cpp
)

target_link_libraries(fcfs_priority_experiment PRIVATE elevator_core)

# Ahmad - concurrent maintenance resource experiment
add_executable(ahmad_resource_experiment
    experiments/ahmad_resource_experiment.cpp
)

target_link_libraries(ahmad_resource_experiment PRIVATE elevator_core)

# Emergency Recall completion-time experiment (1, 2, and 3 active cars)
add_executable(emergency_recall_experiment
    experiments/emergency_recall_experiment.cpp
)
target_link_libraries(emergency_recall_experiment PRIVATE elevator_core)


# Testing
enable_testing()

add_executable(test_phase2_core
    tests/unit/test_phase2_core.cpp
)
target_link_libraries(test_phase2_core PRIVATE elevator_core)
add_test(NAME Phase2CoreTests COMMAND test_phase2_core)

add_executable(test_phase3_car_controller
    tests/unit/test_phase3_car_controller.cpp
)
target_link_libraries(test_phase3_car_controller PRIVATE elevator_core)
add_test(NAME Phase3CarControllerTests COMMAND test_phase3_car_controller)

add_executable(test_phase4_dispatcher
    tests/unit/test_phase4_dispatcher.cpp
)
target_link_libraries(test_phase4_dispatcher PRIVATE elevator_core)
add_test(NAME Phase4DispatcherTests COMMAND test_phase4_dispatcher)

add_executable(test_phase5_energy_maintenance
    tests/unit/test_phase5_energy_maintenance.cpp
)
target_link_libraries(test_phase5_energy_maintenance PRIVATE elevator_core)
add_test(NAME Phase5EnergyMaintenanceTests COMMAND test_phase5_energy_maintenance)

add_executable(test_phase6_ipc_processes
    tests/integration/test_phase6_ipc_processes.cpp
)
target_link_libraries(test_phase6_ipc_processes PRIVATE elevator_core)
add_dependencies(test_phase6_ipc_processes elevator_module_proc)
add_test(NAME Phase6IpcProcessesTests COMMAND test_phase6_ipc_processes)

add_executable(test_phase7_concurrency_stress
    tests/stress/test_phase7_concurrency_stress.cpp
)
target_link_libraries(test_phase7_concurrency_stress PRIVATE elevator_core)
add_test(NAME Phase7ConcurrencyStressTests COMMAND test_phase7_concurrency_stress)

add_executable(test_phase8_persistence
    tests/integration/test_phase8_persistence.cpp
)
target_link_libraries(test_phase8_persistence PRIVATE elevator_core)
add_test(NAME Phase8PersistenceTests COMMAND test_phase8_persistence)

add_executable(test_phase9_gui
    tests/integration/test_phase9_gui.cpp
)
target_link_libraries(test_phase9_gui PRIVATE elevator_core)
add_test(NAME Phase9GuiIntegrationTests COMMAND test_phase9_gui)


add_executable(test_phase11_end_to_end_scenarios
    tests/e2e/test_phase11_end_to_end_scenarios.cpp
)
target_link_libraries(test_phase11_end_to_end_scenarios PRIVATE elevator_core)
add_dependencies(test_phase11_end_to_end_scenarios elevator_module_proc)
add_test(NAME Phase11EndToEndScenariosTests COMMAND test_phase11_end_to_end_scenarios)
add_subdirectory(module1-242731/tests)

# Live IPC tests use the worker executable in the top-level build directory.
foreach(case_path IN ITEMS
    module2-242686/tests/test_dispatch_cycle
    module2-242686/tests/test_retry
    module2-242686/tests/test_fifo_retry
    module3-242716/tests/test_energy_audit
    module3-242716/tests/test_jobs
    module3-242716/tests/test_recall_fault)
    get_filename_component(case_name "${case_path}" NAME)
    add_executable(${case_name} "${case_path}.cpp")
    target_link_libraries(${case_name} PRIVATE elevator_core)
    add_dependencies(${case_name} elevator_module_proc)
    add_test(NAME ${case_name} COMMAND ${case_name})
    set_tests_properties(${case_name} PROPERTIES TIMEOUT 60)
endforeach()
