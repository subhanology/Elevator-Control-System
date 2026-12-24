#include "car_controller/StopScheduler.h"

#include <cstdlib>

#include "car_controller/Elevator.h"

namespace elevator::car_controller {

bool StopScheduler::hasStopsAbove(
    int floor,
    const std::array<bool, config::kMaxFloor + 1>& activeStops) {
    for (int f = floor + 1; f <= config::kMaxFloor; ++f) {
        if (activeStops[f]) {
            return true;
        }
    }
    return false;
}

bool StopScheduler::hasStopsBelow(
    int floor,
    const std::array<bool, config::kMaxFloor + 1>& activeStops) {
    for (int f = floor - 1; f >= config::kMinFloor; --f) {
        if (activeStops[f]) {
            return true;
        }
    }
    return false;
}

ScheduleDecision StopScheduler::decideNextStep(
    int currentFloor,
    Direction currentDirection,
    const std::array<bool, config::kMaxFloor + 1>& activeStops,
    SchedulingAlgorithm algorithm) {
    const bool above = hasStopsAbove(currentFloor, activeStops);
    const bool below = hasStopsBelow(currentFloor, activeStops);

    if (!above && !below) {
        if (currentFloor >= config::kMinFloor &&
            currentFloor <= config::kMaxFloor &&
            activeStops[currentFloor]) {
            return ScheduleDecision{currentFloor, Direction::NONE, false};
        }
        return ScheduleDecision{std::nullopt, Direction::NONE, false};
    }

    if (currentDirection == Direction::UP) {
        if (above) {
            for (int f = currentFloor + 1; f <= config::kMaxFloor; ++f) {
                if (activeStops[f]) {
                    return ScheduleDecision{f, Direction::UP, false};
                }
            }
        }
        // No stops above: SCAN continues to top boundary before reversing; LOOK reverses now
        if (algorithm == SchedulingAlgorithm::SCAN && currentFloor < config::kMaxFloor) {
            return ScheduleDecision{config::kMaxFloor, Direction::UP, true};
        }
        for (int f = currentFloor - 1; f >= config::kMinFloor; --f) {
            if (activeStops[f]) {
                return ScheduleDecision{f, Direction::DOWN, false};
            }
        }
    } else if (currentDirection == Direction::DOWN) {
        if (below) {
            for (int f = currentFloor - 1; f >= config::kMinFloor; --f) {
                if (activeStops[f]) {
                    return ScheduleDecision{f, Direction::DOWN, false};
                }
            }
        }
        // No stops below: SCAN continues to bottom boundary before reversing; LOOK reverses now
        if (algorithm == SchedulingAlgorithm::SCAN && currentFloor > config::kMinFloor) {
            return ScheduleDecision{config::kMinFloor, Direction::DOWN, true};
        }
        for (int f = currentFloor + 1; f <= config::kMaxFloor; ++f) {
            if (activeStops[f]) {
                return ScheduleDecision{f, Direction::UP, false};
            }
        }
    } else {
        int bestFloor = 0;
        int bestDist = config::kMaxFloor + 1;
        for (int f = config::kMinFloor; f <= config::kMaxFloor; ++f) {
            if (activeStops[f]) {
                const int dist = std::abs(f - currentFloor);
                if (dist < bestDist) {
                    bestDist = dist;
                    bestFloor = f;
                }
            }
        }
        if (bestFloor != 0) {
            Direction dir = Direction::NONE;
            if (bestFloor > currentFloor) {
                dir = Direction::UP;
            } else if (bestFloor < currentFloor) {
                dir = Direction::DOWN;
            }
            return ScheduleDecision{bestFloor, dir, false};
        }
    }

    return ScheduleDecision{std::nullopt, Direction::NONE, false};
}

AlgorithmBenchmarkResult StopScheduler::evaluateWorkload(
    SchedulingAlgorithm algorithm,
    int initialFloor,
    Direction initialDirection,
    const std::vector<int>& requestedFloors) {
    Elevator simCar('S', initialFloor);
    simCar.setSchedulingAlgorithm(algorithm);


    for (int floor : requestedFloors) {
        simCar.addCabinRequest(floor);
    }

    simCar.setInitialDirection(initialDirection);
    uint64_t elapsed = 0, waitSum = 0;
    constexpr int kMaxSafetyTicks = 500;
    for (int tick = 0; tick < kMaxSafetyTicks; ++tick) {
        if (simCar.state() == ElevatorOperationalState::IDLE && !simCar.hasPendingStops()) {
            break;
        }
        const auto before = simCar.getSnapshot();
        elapsed += before.doorStatus == DoorStatus::CLOSED ?
            config::kFloorTravelTickMs : config::kDoorOperationTickMs;
        simCar.tick();
        if (simCar.getSnapshot().completedTrips > before.completedTrips) waitSum += elapsed;
    }

    const auto snap = simCar.getSnapshot();
    AlgorithmBenchmarkResult result{};
    result.algorithm = algorithm;
    result.totalTravelDistance = snap.totalDistanceTravelled;
    result.totalMovementTimeMs = snap.estimatedMovementTimeMs;
    result.completedStops = snap.completedTrips;
    if (snap.completedTrips > 0) {
        const double totalWaitMs =
            static_cast<double>(waitSum);
        result.averageWaitingTimeMs = totalWaitMs / static_cast<double>(snap.completedTrips);
    }
    return result;
}

}  // namespace elevator::car_controller
