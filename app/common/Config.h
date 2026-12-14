#pragma once

#include <array>
#include <cstddef>

namespace elevator::config {

inline constexpr const char* kProjectName =
    "B2 - Intelligent Elevator Control and Management System";

inline constexpr int kMinFloor = 1;
inline constexpr int kMaxFloor = 10;
inline constexpr std::size_t kElevatorCount = 3;
inline constexpr std::array<char, kElevatorCount> kElevatorIds = {'A', 'B', 'C'};
inline constexpr int kDefaultMaxCapacity = 8;

inline constexpr int kFloorTravelTickMs = 500;
inline constexpr int kDoorOperationTickMs = 300;

}  // namespace elevator::config
