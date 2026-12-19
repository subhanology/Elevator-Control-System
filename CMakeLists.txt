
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

    # Member 1 - Subhan: Car Controller
    module1-242731/car_controller/Elevator.cpp
    module1-242731/car_controller/StopScheduler.cpp
    module1-242731/car_controller/CarController.cpp

    # Member 2 - Jawad: Centralized Dispatcher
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

    # GUI
    app/gui/ElevatorShaftWidget.cpp
    app/gui/MainWindow.cpp

    # Explicit Qt headers for AUTOMOC
    app/gui/ElevatorShaftWidget.h
    app/gui/MainWindow.h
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

# SCAN vs LOOK experiment
add_executable(scan_look_experiment
    experiments/scan_look_experiment.cpp
)
target_link_libraries(scan_look_experiment PRIVATE elevator_core)

# FCFS vs Priority experiment
add_executable(fcfs_priority_experiment
    experiments/fcfs_priority_experiment.cpp
)
target_link_libraries(fcfs_priority_experiment PRIVATE elevator_core)

# Ahmad - concurrent maintenance resource experiment
add_executable(ahmad_resource_experiment
    experiments/ahmad_resource_experiment.cpp
)
target_link_libraries(ahmad_resource_experiment PRIVATE elevator_core)

# Testing
enable_testing()

# Phase 3 - Car Controller
add_executable(test_phase3_car_controller
    tests/unit/test_phase3_car_controller.cpp
)
target_link_libraries(test_phase3_car_controller PRIVATE elevator_core)

add_test(
    NAME Phase3CarControllerTests
    COMMAND test_phase3_car_controller
)

# Phase 4 - Centralized Dispatcher
add_executable(test_phase4_dispatcher
    tests/unit/test_phase4_dispatcher.cpp
)
target_link_libraries(test_phase4_dispatcher PRIVATE elevator_core)

add_test(
    NAME Phase4DispatcherTests
    COMMAND test_phase4_dispatcher
)

message(STATUS "Elevator Control System - Full Application Configuration")
