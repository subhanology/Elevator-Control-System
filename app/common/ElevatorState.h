#pragma once

#include <array>
#include <cstdint>

#include "common/Config.h"
#include "common/Types.h"

namespace elevator {

struct ElevatorSnapshot {
    char elevatorId = 'A';
    int currentFloor = config::kMinFloor;
    Direction currentDirection = Direction::NONE;
    ElevatorOperationalState state = ElevatorOperationalState::IDLE;
    DoorStatus doorStatus = DoorStatus::CLOSED;

    int occupancy = 0;
    int maxCapacity = config::kDefaultMaxCapacity;
    bool available = true;
    bool emergencyRecallActive = false;
    SchedulingAlgorithm activeAlgorithm = SchedulingAlgorithm::LOOK;

    int nextTargetFloor = 0;
    int pendingStopCount = 0;
    std::array<bool, config::kMaxFloor + 1> pendingStops{};

    uint64_t estimatedMovementTimeMs = 0;
    uint64_t totalDistanceTravelled = 0;
    uint64_t completedTrips = 0;
};

}  // namespace elevator
