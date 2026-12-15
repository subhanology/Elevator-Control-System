#include "dispatcher/AssignmentEngine.h"

#include <cstdlib>

namespace elevator::dispatcher {

AssignmentEngine::AssignmentEngine(ScoringWeights weights)
    : weights_(weights) {}

bool AssignmentEngine::isEligible(const ElevatorSnapshot& snapshot,
                                  bool underMaintenance) noexcept {
    if (!snapshot.available || underMaintenance) {
        return false;
    }
    if (snapshot.emergencyRecallActive ||
        snapshot.state == ElevatorOperationalState::EMERGENCY_RECALL ||
        snapshot.state == ElevatorOperationalState::OUT_OF_SERVICE) {
        return false;
    }
    if (snapshot.occupancy >= snapshot.maxCapacity) {
        return false;
    }
    return true;
}

ElevatorEvaluation AssignmentEngine::evaluateElevator(const HallRequest& request,
                                                      const ElevatorSnapshot& snapshot,
                                                      bool underMaintenance) const noexcept {
    ElevatorEvaluation eval{};
    eval.elevatorId = snapshot.elevatorId;
    eval.eligible = isEligible(snapshot, underMaintenance);
    if (!eval.eligible) {
        return eval;
    }

    const int distance = std::abs(snapshot.currentFloor - request.floor);
    double score = weights_.baseScore;
    score -= static_cast<double>(distance) * weights_.distancePenaltyPerFloor;
    score -= static_cast<double>(snapshot.pendingStopCount) * weights_.stopQueuePenaltyPerStop;
    score -= static_cast<double>(snapshot.occupancy) * weights_.occupancyPenaltyPerPassenger;

    if (snapshot.state == ElevatorOperationalState::IDLE ||
        snapshot.currentDirection == Direction::NONE) {
        score += weights_.idleBonus;
    } else if (snapshot.currentDirection == request.direction) {
        const bool approachingUp =
            (snapshot.currentDirection == Direction::UP && snapshot.currentFloor <= request.floor);
        const bool approachingDown =
            (snapshot.currentDirection == Direction::DOWN && snapshot.currentFloor >= request.floor);
        if (approachingUp || approachingDown) {
            score += weights_.sameDirectionBonus;
        } else {
            score -= weights_.oppositeDirectionPenalty;
        }
    } else {
        score -= weights_.oppositeDirectionPenalty;
    }

    eval.score = score;
    return eval;
}

std::optional<char> AssignmentEngine::selectBestElevator(
    const HallRequest& request,
    const std::array<ElevatorSnapshot, config::kElevatorCount>& snapshots,
    const std::array<bool, config::kElevatorCount>& maintenanceFlags) const noexcept {
    bool found = false;
    char bestId = '\0';
    double bestScore = -1000000.0;

    for (std::size_t i = 0; i < config::kElevatorCount; ++i) {
        const ElevatorEvaluation eval =
            evaluateElevator(request, snapshots[i], maintenanceFlags[i]);
        if (!eval.eligible) {
            continue;
        }
        if (!found || eval.score > bestScore) {
            found = true;
            bestScore = eval.score;
            bestId = eval.elevatorId;
        }
    }

    if (!found) {
        return std::nullopt;
    }
    return bestId;
}

}  // namespace elevator::dispatcher
