#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "energy_maintenance/BankerAlgorithm.h"

namespace elevator::energy_maintenance {

struct DeadlockDetectionResult {
    bool deadlockDetected = false;
    std::vector<std::size_t> blockedTaskIndices;
    std::vector<std::string> blockedTaskLabels;
    std::vector<std::size_t> completionOrder;
    uint64_t detectionTimeNs = 0;
};

class DeadlockDetector {
public:
    static DeadlockDetectionResult detect(
        const ResourceVector& available,
        const std::vector<std::string>& taskLabels,
        const std::vector<ResourceVector>& allocation,
        const std::vector<ResourceVector>& outstandingRequests);
};

}  // namespace elevator::energy_maintenance
