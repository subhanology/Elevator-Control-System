
cmake_minimum_required(VERSION 3.16)

project(ElevatorControlSystem VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(elevator_common INTERFACE)

target_include_directories(elevator_common INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/app
)

message(STATUS "Elevator Control System - Initial project foundation")
