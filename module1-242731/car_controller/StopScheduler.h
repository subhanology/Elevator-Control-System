#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "common/Config.h"
#include "common/Types.h"

namespace elevator::car_controller {

struct ScheduleDecision {
    std::optional<int> targetFloor;
    Direction effectiveDirection = Direction::NONE;
    bool boundarySweep = false;
};

struct AlgorithmBenchmarkResult {
    SchedulingAlgorithm algorithm = SchedulingAlgorithm::LOOK;
    uint64_t totalTravelDistance = 0;
    uint64_t totalMovementTimeMs = 0;
    double averageWaitingTimeMs = 0.0;
    uint64_t completedStops = 0;
};

class StopScheduler {
public:
    static ScheduleDecision decideNextStep(
        int currentFloor,
        Direction currentDirection,
        const std::array<bool, config::kMaxFloor + 1>& activeStops,
        SchedulingAlgorithm algorithm);

    static AlgorithmBenchmarkResult evaluateWorkload(
        SchedulingAlgorithm algorithm,
        int initialFloor,
        Direction initialDirection,
        const std::vector<int>& requestedFloors);

private:
    static bool hasStopsAbove(int floor,
                              const std::array<bool, config::kMaxFloor + 1>& activeStops);
    static bool hasStopsBelow(int floor,
                              const std::array<bool, config::kMaxFloor + 1>& activeStops);
};

}  // namespace elevator::car_controller
