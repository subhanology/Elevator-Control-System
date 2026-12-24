#include "dispatcher/RequestQueue.h"

namespace elevator::dispatcher {

RequestQueue::RequestQueue(uint64_t agingIntervalMs)
    : nextRequestId_(1),
      agingIntervalMs_(agingIntervalMs > 0 ? agingIntervalMs : 1000) {}

ErrorCode RequestQueue::validateHallCall(int floor, Direction direction) noexcept {
    if (floor < config::kMinFloor || floor > config::kMaxFloor) {
        return ErrorCode::INVALID_FLOOR;
    }
    if (direction == Direction::NONE) {
        return ErrorCode::INVALID_DIRECTION;
    }
    if (floor == config::kMinFloor && direction == Direction::DOWN) {
        return ErrorCode::INVALID_DIRECTION;
    }
    if (floor == config::kMaxFloor && direction == Direction::UP) {
        return ErrorCode::INVALID_DIRECTION;
    }
    return ErrorCode::OK;
}

ErrorCode RequestQueue::enqueue(int floor,
                                Direction direction,
                                int priority,
                                uint64_t timestampMs,
                                uint64_t* outRequestId) {
    const ErrorCode valid = validateHallCall(floor, direction);
    if (valid != ErrorCode::OK) {
        return valid;
    }

    HallRequest req{};
    req.requestId = nextRequestId_++;
    req.floor = floor;
    req.direction = direction;
    req.requestTimestampMs = timestampMs;
    req.priority = priority > 0 ? priority : 1;
    req.assignedElevator = '\0';
    req.assignmentTimestampMs = 0;
    req.completed = false;

    requests_.push_back(req);
    if (outRequestId != nullptr) {
        *outRequestId = req.requestId;
    }
    return ErrorCode::OK;
}

int RequestQueue::computeEffectivePriority(const HallRequest& req, uint64_t nowMs) const noexcept {
    int agedBonus = 0;
    if (nowMs > req.requestTimestampMs && agingIntervalMs_ > 0) {
        agedBonus = static_cast<int>((nowMs - req.requestTimestampMs) / agingIntervalMs_);
    }
    return req.priority + agedBonus;
}

std::optional<HallRequest> RequestQueue::peekNext(SchedulingAlgorithm algorithm,
                                                  uint64_t nowMs) const {
    const HallRequest* best = nullptr;
    int bestEffectivePriority = -1;

    for (const auto& req : requests_) {
        if (req.completed || req.assignedElevator != '\0') {
            continue;
        }

        if (algorithm == SchedulingAlgorithm::FCFS) {
            if (best == nullptr ||
                req.requestTimestampMs < best->requestTimestampMs ||
                (req.requestTimestampMs == best->requestTimestampMs &&
                 req.requestId < best->requestId)) {
                best = &req;
            }
        } else {
            const int effPriority = computeEffectivePriority(req, nowMs);
            if (best == nullptr ||
                effPriority > bestEffectivePriority ||
                (effPriority == bestEffectivePriority &&
                 req.requestTimestampMs < best->requestTimestampMs) ||
                (effPriority == bestEffectivePriority &&
                 req.requestTimestampMs == best->requestTimestampMs &&
                 req.requestId < best->requestId)) {
                best = &req;
                bestEffectivePriority = effPriority;
            }
        }
    }

    if (best == nullptr) {
        return std::nullopt;
    }
    return *best;
}

bool RequestQueue::markAssigned(uint64_t requestId,
                                char elevatorId,
                                uint64_t assignmentTimestampMs) {
    for (auto& req : requests_) {
        if (req.requestId == requestId && !req.completed && req.assignedElevator == '\0') {
            req.assignedElevator = elevatorId;
            req.assignmentTimestampMs = assignmentTimestampMs;
            return true;
        }
    }
    return false;
}

bool RequestQueue::markCompleted(uint64_t requestId) {
    for (auto& req : requests_) {
        if (req.requestId == requestId && !req.completed) {
            req.completed = true;
            return true;
        }
    }
    return false;
}

bool RequestQueue::reply(uint64_t id, char car, uint64_t attempt, bool accepted) {
    for (auto& r : requests_) {
        if (r.requestId != id || r.completed || r.acknowledged ||
            r.assignedElevator != car || r.assignmentTimestampMs != attempt) continue;
        if (accepted) r.acknowledged = true;
        else {
            r.assignedElevator = '\0';
            r.assignmentTimestampMs = 0;
        }
        return true;
    }
    return false;
}

// Keep the original arrival and priority on a failed delivery or lost car.
std::size_t RequestQueue::retry(char failedCar, uint64_t now) {
    std::size_t count = 0;
    for (auto& r : requests_) {
        if (r.completed || !r.assignedElevator) continue;
        if (failedCar ? r.assignedElevator != failedCar :
            (r.acknowledged || now < r.assignmentTimestampMs || now-r.assignmentTimestampMs < 3000))
            continue;
        r.assignedElevator = '\0';
        r.assignmentTimestampMs = 0;
        r.acknowledged = false;
        ++count;
    }
    return count;
}

void RequestQueue::clearPending() {
    std::vector<HallRequest> retained;
    retained.reserve(requests_.size());
    for (const auto& req : requests_) {
        if (req.completed || req.assignedElevator != '\0') {
            retained.push_back(req);
        }
    }
    requests_ = std::move(retained);
}

void RequestQueue::setAgingIntervalMs(uint64_t intervalMs) noexcept {
    if (intervalMs > 0) {
        agingIntervalMs_ = intervalMs;
    }
}

std::size_t RequestQueue::pendingCount() const noexcept {
    std::size_t count = 0;
    for (const auto& req : requests_) {
        if (!req.completed && req.assignedElevator == '\0') {
            ++count;
        }
    }
    return count;
}

std::size_t RequestQueue::activeAssignedCount() const noexcept {
    std::size_t count = 0;
    for (const auto& req : requests_) {
        if (!req.completed && req.assignedElevator != '\0') {
            ++count;
        }
    }
    return count;
}

std::size_t RequestQueue::completedCount() const noexcept {
    std::size_t count = 0;
    for (const auto& req : requests_) {
        if (req.completed) {
            ++count;
        }
    }
    return count;
}

}  // namespace elevator::dispatcher
