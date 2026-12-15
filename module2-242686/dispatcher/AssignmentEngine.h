#pragma once

#include <array>
#include <optional>

#include "common/Config.h"
#include "common/ElevatorState.h"
#include "common/Types.h"

namespace elevator::dispatcher {

struct ScoringWeights {
    double baseScore = 100.0;
    double distancePenaltyPerFloor = 10.0;
    double sameDirectionBonus = 25.0;
    double idleBonus = 15.0;
    double oppositeDirectionPenalty = 20.0;
    double stopQueuePenaltyPerStop = 6.0;
    double occupancyPenaltyPerPassenger = 3.0;
};

struct ElevatorEvaluation {
    char elevatorId = '\0';
    bool eligible = false;
    double score = -1000000.0;
};

class AssignmentEngine {
public:
    explicit AssignmentEngine(ScoringWeights weights = ScoringWeights{});

    void setWeights(const ScoringWeights& weights) noexcept { weights_ = weights; }
    const ScoringWeights& weights() const noexcept { return weights_; }

    static bool isEligible(const ElevatorSnapshot& snapshot, bool underMaintenance) noexcept;

    ElevatorEvaluation evaluateElevator(const HallRequest& request,
                                        const ElevatorSnapshot& snapshot,
                                        bool underMaintenance) const noexcept;

    std::optional<char> selectBestElevator(
        const HallRequest& request,
        const std::array<ElevatorSnapshot, config::kElevatorCount>& snapshots,
        const std::array<bool, config::kElevatorCount>& maintenanceFlags) const noexcept;

private:
    ScoringWeights weights_;
};

}  // namespace elevator::dispatcher
