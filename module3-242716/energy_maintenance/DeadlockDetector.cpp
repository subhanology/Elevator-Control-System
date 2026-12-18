#include "energy_maintenance/DeadlockDetector.h"

#include <chrono>

namespace elevator::energy_maintenance {

namespace {

bool isZeroVector(const ResourceVector& vec) noexcept {
    for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
        if (vec[r] != 0) {
            return false;
        }
    }
    return true;
}

bool requestFitsWork(const ResourceVector& req, const ResourceVector& work) noexcept {
    for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
        if (req[r] > work[r]) {
            return false;
        }
    }
    return true;
}

}  // namespace

DeadlockDetectionResult DeadlockDetector::detect(
    const ResourceVector& available,
    const std::vector<std::string>& taskLabels,
    const std::vector<ResourceVector>& allocation,
    const std::vector<ResourceVector>& outstandingRequests) {
    const auto start = std::chrono::steady_clock::now();

    const std::size_t n = taskLabels.size();
    DeadlockDetectionResult result{};
    if (allocation.size() != n || outstandingRequests.size() != n) {
        return result;
    }

    ResourceVector work = available;
    std::vector<bool> finish(n, false);

    // Tasks holding zero resources cannot participate in a circular hold-and-wait deadlock
    for (std::size_t i = 0; i < n; ++i) {
        if (isZeroVector(allocation[i])) {
            finish[i] = true;
            result.completionOrder.push_back(i);
        }
    }

    bool progress = true;
    while (progress) {
        progress = false;
        for (std::size_t i = 0; i < n; ++i) {
            if (!finish[i] && requestFitsWork(outstandingRequests[i], work)) {
                for (std::size_t r = 0; r < kMaintenanceResourceTypes; ++r) {
                    work[r] += allocation[i][r];
                }
                finish[i] = true;
                result.completionOrder.push_back(i);
                progress = true;
            }
        }
    }

    for (std::size_t i = 0; i < n; ++i) {
        if (!finish[i]) {
            result.deadlockDetected = true;
            result.blockedTaskIndices.push_back(i);
            result.blockedTaskLabels.push_back(taskLabels[i]);
        }
    }

    const auto end = std::chrono::steady_clock::now();
    result.detectionTimeNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count());
    return result;
}

}  // namespace elevator::energy_maintenance
