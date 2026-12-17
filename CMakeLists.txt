
cmake_minimum_required(VERSION 3.16)

project(ElevatorControlSystem VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_options(-Wall -Wextra -pedantic)

find_package(Threads REQUIRED)

# Shared project interfaces
add_library(elevator_common INTERFACE)

target_include_directories(elevator_common INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/app
)

# Module 1 - Subhan: Car Controller
add_library(car_controller STATIC
    module1-242731/car_controller/Elevator.cpp
    module1-242731/car_controller/StopScheduler.cpp
    module1-242731/car_controller/CarController.cpp
)

target_include_directories(car_controller PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/app
    ${CMAKE_CURRENT_SOURCE_DIR}/module1-242731
)

target_link_libraries(car_controller PUBLIC
    elevator_common
    Threads::Threads
)

# Module 2 - Jawad: Centralized Dispatcher
add_library(centralized_dispatcher STATIC
    module2-242686/dispatcher/RequestQueue.cpp
    module2-242686/dispatcher/AssignmentEngine.cpp
    module2-242686/dispatcher/Dispatcher.cpp
    app/synchronization/SyncPrimitives.cpp
)

target_include_directories(centralized_dispatcher PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/app
    ${CMAKE_CURRENT_SOURCE_DIR}/module1-242731
    ${CMAKE_CURRENT_SOURCE_DIR}/module2-242686
)

target_link_libraries(centralized_dispatcher PUBLIC
    elevator_common
    car_controller
    Threads::Threads
)

# Unit tests
enable_testing()

# Phase 3 - Car Controller
add_executable(test_phase3_car_controller
    tests/unit/test_phase3_car_controller.cpp
)

target_link_libraries(test_phase3_car_controller PRIVATE
    car_controller
)

add_test(
    NAME Phase3CarControllerTests
    COMMAND test_phase3_car_controller
)

# Phase 4 - Centralized Dispatcher
add_executable(test_phase4_dispatcher
    tests/unit/test_phase4_dispatcher.cpp
)

target_link_libraries(test_phase4_dispatcher PRIVATE
    centralized_dispatcher
)

add_test(
    NAME Phase4DispatcherTests
    COMMAND test_phase4_dispatcher
)

message(STATUS "Elevator Control System - Dispatcher milestone")
