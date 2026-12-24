#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "common/Config.h"
#include "common/Types.h"

namespace elevator::dispatcher {

class RequestQueue {
public:
    explicit RequestQueue(uint64_t agingIntervalMs = 1000);

    static ErrorCode validateHallCall(int floor, Direction direction) noexcept;

    ErrorCode enqueue(int floor,
                      Direction direction,
                      int priority,
                      uint64_t timestampMs,
                      uint64_t* outRequestId = nullptr);

    std::optional<HallRequest> peekNext(SchedulingAlgorithm algorithm,
                                        uint64_t nowMs) const;

    bool markAssigned(uint64_t requestId,
                      char elevatorId,
                      uint64_t assignmentTimestampMs);

    bool markCompleted(uint64_t requestId);
    void clearPending();
    bool reply(uint64_t id, char car, uint64_t attempt, bool accepted);
    std::size_t retry(char failedCar, uint64_t now);

    int computeEffectivePriority(const HallRequest& req, uint64_t nowMs) const noexcept;
    void setAgingIntervalMs(uint64_t intervalMs) noexcept;
    uint64_t agingIntervalMs() const noexcept { return agingIntervalMs_; }

    std::size_t pendingCount() const noexcept;
    std::size_t activeAssignedCount() const noexcept;
    std::size_t completedCount() const noexcept;
    std::size_t totalCount() const noexcept { return requests_.size(); }

    const std::vector<HallRequest>& allRequests() const noexcept { return requests_; }

private:
    uint64_t nextRequestId_;
    uint64_t agingIntervalMs_;
    std::vector<HallRequest> requests_;
};

}  // namespace elevator::dispatcher
