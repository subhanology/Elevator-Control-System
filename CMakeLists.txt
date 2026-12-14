
cmake_minimum_required(VERSION 3.16)

project(ElevatorControlSystem VERSION 0.2.0 LANGUAGES CXX)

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

# Phase 3 - Car Controller Unit Test
enable_testing()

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

message(STATUS "Elevator Control System - Car Controller milestone")
