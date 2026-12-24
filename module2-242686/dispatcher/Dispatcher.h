#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

#include "common/Config.h"
#include "common/ElevatorState.h"
#include "common/Types.h"
#include "dispatcher/AssignmentEngine.h"
#include "dispatcher/RequestQueue.h"
#include "synchronization/SyncPrimitives.h"

namespace elevator::dispatcher
{

    struct DispatcherStats
    {
        SchedulingAlgorithm activeAlgorithm = SchedulingAlgorithm::FCFS;
        std::size_t totalReceived = 0;
        std::size_t pendingCount = 0;
        std::size_t assignedCount = 0;
        std::size_t completedCount = 0;
        double averageWaitingTimeMs = 0.0;
        uint64_t maxWaitingTimeMs = 0;
    };

    struct DispatchBenchmarkInput
    {
        int floor = 1;
        Direction direction = Direction::UP;
        int priority = 1;
        uint64_t arrivalTimeMs = 0;
    };

    class Dispatcher
    {
    public:
        explicit Dispatcher(SchedulingAlgorithm algorithm = SchedulingAlgorithm::PRIORITY,
                            uint64_t agingIntervalMs = 1000);

        void setSchedulingAlgorithm(SchedulingAlgorithm algorithm);
        SchedulingAlgorithm schedulingAlgorithm() const;

        void setAgingIntervalMs(uint64_t intervalMs);
        void setScoringWeights(const ScoringWeights &weights);

        // Telemetry and restriction updates from Car Controller & Energy/Maintenance
        void updateElevatorTelemetry(const ElevatorSnapshot &snapshot);
        void updateAllTelemetry(const std::array<ElevatorSnapshot, config::kElevatorCount> &snapshots);
        ErrorCode setMaintenanceRestriction(char elevatorId, bool underMaintenance);
        void setEmergencyRecallActive(bool active);
        bool isEmergencyRecallActive() const;

        // Hall request intake and assignment
        ErrorCode submitHallRequest(int floor,
                                    Direction direction,
                                    int priority = 1,
                                    uint64_t *outRequestId = nullptr,
                                    uint64_t explicitTimestampMs = 0);

        std::optional<HallRequest> dispatchNext(uint64_t explicitNowMs = 0);
        std::vector<HallRequest> dispatchAllAvailable(uint64_t explicitNowMs = 0);
        bool assignmentReply(uint64_t id, char car, uint64_t attempt, bool accepted);
        bool retryUnanswered(uint64_t now = 0);
        bool markRequestCompleted(uint64_t requestId);

        DispatcherStats getStatistics(uint64_t explicitNowMs = 0) const;
        int waitingRequestSemaphoreValue();
        std::vector<HallRequest> getRequestHistory() const;

        // Deterministic algorithm benchmark comparing FCFS vs Priority + Aging
        static DispatcherStats evaluateAlgorithmWorkload(
            SchedulingAlgorithm algorithm,
            uint64_t agingIntervalMs,
            const std::vector<DispatchBenchmarkInput> &arrivals,
            uint64_t dispatchStepIntervalMs = 250);

    private:
        static uint64_t currentMonotonicMs();
        int indexForId(char elevatorId) const noexcept;

        mutable std::mutex mutex_;
        SchedulingAlgorithm algorithm_;
        bool emergencyRecallActive_;
        RequestQueue queue_;
        elevator::sync::PosixSemaphore waitingRequests_{0};
        AssignmentEngine engine_;
        std::array<ElevatorSnapshot, config::kElevatorCount> latestSnapshots_;
        std::array<bool, config::kElevatorCount> maintenanceRestricted_;
    };

} // namespace elevator::dispatcher
