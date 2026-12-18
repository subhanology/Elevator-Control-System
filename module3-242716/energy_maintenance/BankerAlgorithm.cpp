#include "energy_maintenance/BankerAlgorithm.h"

#include <chrono>

namespace elevator::energy_maintenance {

bool BankerAlgorithm::lessOrEqual(const ResourceVector& lhs,
                                  const ResourceVector& rhs) noexcept {
    for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
        if (lhs[r] > rhs[r]) {
            return false;
        }
    }
    return true;
}

bool BankerAlgorithm::configure(const ResourceVector& totalResources,
                                const std::vector<std::string>& taskLabels,
                                const std::vector<ResourceVector>& maxDemand,
                                const std::vector<ResourceVector>& initialAllocation) {
    const std::size_t n = taskLabels.size();
    if (maxDemand.size() != n || initialAllocation.size() != n) {
        return false;
    }

    for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
        if (totalResources[r] < 0) {
            return false;
        }
    }

    ResourceVector allocatedSum{};
    std::vector<ResourceVector> computedNeed(n);

    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
            if (maxDemand[i][r] < 0 || initialAllocation[i][r] < 0) {
                return false;
            }
            if (initialAllocation[i][r] > maxDemand[i][r]) {
                return false;
            }
            computedNeed[i][r] = maxDemand[i][r] - initialAllocation[i][r];
            allocatedSum[r] += initialAllocation[i][r];
        }
    }

    ResourceVector avail{};
    for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
        if (allocatedSum[r] > totalResources[r]) {
            return false;
        }
        avail[r] = totalResources[r] - allocatedSum[r];
    }

    total_ = totalResources;
    available_ = avail;
    taskLabels_ = taskLabels;
    maxDemand_ = maxDemand;
    allocation_ = initialAllocation;
    need_ = std::move(computedNeed);
    return true;
}

BankerDecisionResult BankerAlgorithm::runSafetyCheckInternal(
    const ResourceVector& workInit,
    const std::vector<ResourceVector>& allocMatrix,
    const std::vector<ResourceVector>& needMatrix) const {
    const auto start = std::chrono::steady_clock::now();

    const std::size_t n = taskLabels_.size();
    ResourceVector work = workInit;
    std::vector<bool> finish(n, false);
    std::vector<std::size_t> sequence;
    sequence.reserve(n);

    bool progress = true;
    while (progress && sequence.size() < n) {
        progress = false;
        for (std::size_t i = 0; i < n; ++i) {
            if (!finish[i] && lessOrEqual(needMatrix[i], work)) {
                for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
                    work[r] += allocMatrix[i][r];
                }
                finish[i] = true;
                sequence.push_back(i);
                progress = true;
            }
        }
    }

    const auto end = std::chrono::steady_clock::now();
    const uint64_t elapsedNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count());

    BankerDecisionResult result{};
    result.decisionTimeNs = elapsedNs;
    if (sequence.size() == n) {
        result.safe = true;
        result.granted = true;
        result.safeSequence = std::move(sequence);
        result.reason = "Safe execution sequence exists";
    } else {
        result.safe = false;
        result.granted = false;
        result.reason = "Unsafe state: no complete safe sequence found";
    }
    return result;
}

BankerDecisionResult BankerAlgorithm::checkSafety() const {
    return runSafetyCheckInternal(available_, allocation_, need_);
}

BankerDecisionResult BankerAlgorithm::requestResources(std::size_t taskIndex,
                                                       const ResourceVector& request) {
    const auto start = std::chrono::steady_clock::now();
    BankerDecisionResult result{};

    if (taskIndex >= taskLabels_.size()) {
        result.reason = "Invalid maintenance task index";
        return result;
    }

    for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
        if (request[r] < 0) {
            result.reason = "Negative resource request rejected";
            return result;
        }
    }

    if (!lessOrEqual(request, need_[taskIndex])) {
        const auto end = std::chrono::steady_clock::now();
        result.decisionTimeNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count());
        result.reason = "Request exceeds declared maximum need";
        return result;
    }

    if (!lessOrEqual(request, available_)) {
        const auto end = std::chrono::steady_clock::now();
        result.decisionTimeNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count());
        result.reason = "Insufficient available maintenance resources";
        return result;
    }

    // Tentatively allocate and verify safe state
    ResourceVector trialAvail = available_;
    auto trialAlloc = allocation_;
    auto trialNeed = need_;

    for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
        trialAvail[r] -= request[r];
        trialAlloc[taskIndex][r] += request[r];
        trialNeed[taskIndex][r] -= request[r];
    }

    result = runSafetyCheckInternal(trialAvail, trialAlloc, trialNeed);
    const auto end = std::chrono::steady_clock::now();
    result.decisionTimeNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count());

    if (result.safe) {
        available_ = trialAvail;
        allocation_ = std::move(trialAlloc);
        need_ = std::move(trialNeed);
        result.granted = true;
        result.reason = "Allocation granted (system remains in SAFE state)";
    } else {
        result.granted = false;
        result.reason = "Allocation denied to avoid UNSAFE state";
    }
    return result;
}

bool BankerAlgorithm::releaseResources(std::size_t taskIndex,
                                       const ResourceVector& release) {
    if (taskIndex >= taskLabels_.size()) {
        return false;
    }
    for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
        if (release[r] < 0 || release[r] > allocation_[taskIndex][r]) {
            return false;
        }
    }
    for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
        allocation_[taskIndex][r] -= release[r];
        need_[taskIndex][r] += release[r];
        available_[r] += release[r];
    }
    return true;
}

BankerSnapshot BankerAlgorithm::getSnapshot() const {
    BankerSnapshot snap{};
    snap.total = total_;
    snap.available = available_;
    snap.taskLabels = taskLabels_;
    snap.maxDemand = maxDemand_;
    snap.allocation = allocation_;
    snap.need = need_;
    return snap;
}

}  // namespace elevator::energy_maintenance
