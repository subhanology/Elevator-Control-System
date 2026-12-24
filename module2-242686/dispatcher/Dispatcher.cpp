#include "dispatcher/Dispatcher.h"

#include <algorithm>
#include <chrono>

namespace elevator::dispatcher
{

    Dispatcher::Dispatcher(SchedulingAlgorithm algorithm, uint64_t agingIntervalMs)
        : algorithm_(algorithm == SchedulingAlgorithm::FCFS
                         ? SchedulingAlgorithm::FCFS
                         : SchedulingAlgorithm::PRIORITY),
          emergencyRecallActive_(false),
          queue_(agingIntervalMs),
          maintenanceRestricted_{false, false, false}
    {
        for (std::size_t i = 0; i < config::kElevatorCount; ++i)
        {
            latestSnapshots_[i].elevatorId = config::kElevatorIds[i];
            latestSnapshots_[i].currentFloor = config::kMinFloor;
            latestSnapshots_[i].available = true;
        }
    }

    uint64_t Dispatcher::currentMonotonicMs()
    {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
    }

    int Dispatcher::indexForId(char elevatorId) const noexcept
    {
        for (std::size_t i = 0; i < config::kElevatorIds.size(); ++i)
        {
            if (config::kElevatorIds[i] == elevatorId)
            {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    void Dispatcher::setSchedulingAlgorithm(SchedulingAlgorithm algorithm)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (algorithm == SchedulingAlgorithm::FCFS || algorithm == SchedulingAlgorithm::PRIORITY)
        {
            algorithm_ = algorithm;
        }
    }

    SchedulingAlgorithm Dispatcher::schedulingAlgorithm() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return algorithm_;
    }

    void Dispatcher::setAgingIntervalMs(uint64_t intervalMs)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.setAgingIntervalMs(intervalMs);
    }

    void Dispatcher::setScoringWeights(const ScoringWeights &weights)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        engine_.setWeights(weights);
    }

    void Dispatcher::updateElevatorTelemetry(const ElevatorSnapshot &snapshot)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const int idx = indexForId(snapshot.elevatorId);
        if (idx >= 0)
        {
            latestSnapshots_[idx] = snapshot;
            if (!snapshot.available && !emergencyRecallActive_ && !snapshot.emergencyRecallActive) {
                auto n = queue_.retry(snapshot.elevatorId, 0);
                while (n > 0) { waitingRequests_.post(); --n; }
            }
        }
    }

    void Dispatcher::updateAllTelemetry(
        const std::array<ElevatorSnapshot, config::kElevatorCount> &snapshots)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto &snap : snapshots)
        {
            const int idx = indexForId(snap.elevatorId);
            if (idx >= 0)
            {
                latestSnapshots_[idx] = snap;
            }
        }
    }

    ErrorCode Dispatcher::setMaintenanceRestriction(char elevatorId, bool underMaintenance)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const int idx = indexForId(elevatorId);
        if (idx < 0)
        {
            return ErrorCode::INVALID_ELEVATOR;
        }
        maintenanceRestricted_[idx] = underMaintenance;
        return ErrorCode::OK;
    }

    void Dispatcher::setEmergencyRecallActive(bool active)
    {
        std::lock_guard<std::mutex> lock(mutex_);

        if (active == emergencyRecallActive_) return;
        emergencyRecallActive_ = active;

        if (active)
        {
            // Cars discard their stop lists on recall. Preserve original call IDs.
            for (auto id : config::kElevatorIds) queue_.retry(id, 0);

            // Pause waiting tokens until normal service resumes.
            while (waitingRequests_.tryWait()) {}
        } else {
            for (std::size_t n = queue_.pendingCount(); n > 0; --n) waitingRequests_.post();
        }
    }

    bool Dispatcher::isEmergencyRecallActive() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return emergencyRecallActive_;
    }

    ErrorCode Dispatcher::submitHallRequest(int floor,
                                            Direction direction,
                                            int priority,
                                            uint64_t *outRequestId,
                                            uint64_t explicitTimestampMs)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (emergencyRecallActive_)
        {
            return ErrorCode::ELEVATOR_UNAVAILABLE;
        }
        const uint64_t ts = (explicitTimestampMs > 0) ? explicitTimestampMs : currentMonotonicMs();
        const ErrorCode result =
            queue_.enqueue(floor, direction, priority, ts, outRequestId);

        if (result == ErrorCode::OK)
        {
            waitingRequests_.post();
        }

        return result;
    }

    std::optional<HallRequest> Dispatcher::dispatchNext(uint64_t explicitNowMs)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (emergencyRecallActive_)
        {
            return std::nullopt;
        }

        const uint64_t nowMs = (explicitNowMs > 0) ? explicitNowMs : currentMonotonicMs();
        const auto nextOpt = queue_.peekNext(algorithm_, nowMs);
        if (!nextOpt.has_value())
        {
            return std::nullopt;
        }

        HallRequest candidate = *nextOpt;
        const auto chosenElevator =
            engine_.selectBestElevator(candidate, latestSnapshots_, maintenanceRestricted_);
        if (!chosenElevator.has_value())
        {
            return std::nullopt;
        }

        if (!queue_.markAssigned(candidate.requestId, *chosenElevator, nowMs))
        {
            return std::nullopt;
        }

        // The request is no longer waiting once successfully assigned.
        waitingRequests_.tryWait();

        candidate.assignedElevator = *chosenElevator;
        candidate.assignmentTimestampMs = nowMs;

        // Increment projected stop load on cached snapshot so batch dispatches balance across cars
        const int idx = indexForId(*chosenElevator);
        if (idx >= 0)
        {
            latestSnapshots_[idx].pendingStopCount += 1;
        }

        return candidate;
    }

    std::vector<HallRequest> Dispatcher::dispatchAllAvailable(uint64_t explicitNowMs)
    {
        std::vector<HallRequest> assignedBatch;
        while (true)
        {
            auto assigned = dispatchNext(explicitNowMs);
            if (!assigned.has_value())
            {
                break;
            }
            assignedBatch.push_back(*assigned);
        }
        return assignedBatch;
    }

    bool Dispatcher::assignmentReply(uint64_t id, char car, uint64_t attempt, bool accepted)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!queue_.reply(id, car, attempt, accepted)) return false;
        if (!accepted) waitingRequests_.post();
        return true;
    }

    bool Dispatcher::retryUnanswered(uint64_t now)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto n = queue_.retry(0, now ? now : currentMonotonicMs());
        for (std::size_t i = 0; i < n; ++i) waitingRequests_.post();
        return n > 0;
    }

    bool Dispatcher::markRequestCompleted(uint64_t requestId)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.markCompleted(requestId);
    }

    DispatcherStats Dispatcher::getStatistics(uint64_t explicitNowMs) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const uint64_t nowMs = (explicitNowMs > 0) ? explicitNowMs : currentMonotonicMs();

        DispatcherStats stats{};
        stats.activeAlgorithm = algorithm_;
        stats.totalReceived = queue_.totalCount();
        stats.pendingCount = queue_.pendingCount();
        stats.assignedCount = queue_.activeAssignedCount();
        stats.completedCount = queue_.completedCount();

        uint64_t totalWait = 0;
        std::size_t waitedSamples = 0;

        for (const auto &req : queue_.allRequests())
        {
            uint64_t wait = 0;
            if (req.assignedElevator != '\0' && req.assignmentTimestampMs >= req.requestTimestampMs)
            {
                wait = req.assignmentTimestampMs - req.requestTimestampMs;
                totalWait += wait;
                ++waitedSamples;
            }
            else if (nowMs >= req.requestTimestampMs)
            {
                wait = nowMs - req.requestTimestampMs;
                totalWait += wait;
                ++waitedSamples;
            }
            if (wait > stats.maxWaitingTimeMs)
            {
                stats.maxWaitingTimeMs = wait;
            }
        }

        if (waitedSamples > 0)
        {
            stats.averageWaitingTimeMs =
                static_cast<double>(totalWait) / static_cast<double>(waitedSamples);
        }
        return stats;
    }

    std::vector<HallRequest> Dispatcher::getRequestHistory() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.allRequests();
    }

    DispatcherStats Dispatcher::evaluateAlgorithmWorkload(
        SchedulingAlgorithm algorithm,
        uint64_t agingIntervalMs,
        const std::vector<DispatchBenchmarkInput> &arrivals,
        uint64_t dispatchStepIntervalMs)
    {
        Dispatcher simDispatcher(algorithm, agingIntervalMs);

        std::vector<DispatchBenchmarkInput> sortedArrivals = arrivals;
        std::sort(sortedArrivals.begin(), sortedArrivals.end(),
                  [](const DispatchBenchmarkInput &a, const DispatchBenchmarkInput &b)
                  {
                      return a.arrivalTimeMs < b.arrivalTimeMs;
                  });

        std::size_t nextIdx = 0;
        uint64_t simClockMs = sortedArrivals.empty() ? 0 : sortedArrivals.front().arrivalTimeMs;
        const uint64_t stepMs = dispatchStepIntervalMs > 0 ? dispatchStepIntervalMs : 250;

        while (nextIdx < sortedArrivals.size() || simDispatcher.getStatistics(simClockMs).pendingCount > 0)
        {
            while (nextIdx < sortedArrivals.size() && sortedArrivals[nextIdx].arrivalTimeMs <= simClockMs)
            {
                const auto &item = sortedArrivals[nextIdx];
                simDispatcher.submitHallRequest(item.floor, item.direction, item.priority, nullptr, item.arrivalTimeMs);
                ++nextIdx;
            }

            const auto assigned = simDispatcher.dispatchNext(simClockMs);
            if (assigned.has_value())
            {
                simDispatcher.markRequestCompleted(assigned->requestId);
            }
            simClockMs += stepMs;
        }

        return simDispatcher.getStatistics(simClockMs);
    }

    int Dispatcher::waitingRequestSemaphoreValue()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return waitingRequests_.value();
    }
} // namespace elevator::dispatcher
