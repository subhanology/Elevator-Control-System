#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace elevator::energy_maintenance {

inline constexpr std::size_t kMaintenanceResourceTypes = 3;

enum MaintenanceResourceIndex : std::size_t {
    RESOURCE_TECHNICIANS = 0,
    RESOURCE_SERVICE_BAYS = 1,
    RESOURCE_SPARE_PART_KITS = 2
};

using ResourceVector = std::array<int, kMaintenanceResourceTypes>;

struct BankerSnapshot {
    ResourceVector total{};
    ResourceVector available{};
    std::vector<std::string> taskLabels;
    std::vector<ResourceVector> maxDemand;
    std::vector<ResourceVector> allocation;
    std::vector<ResourceVector> need;
};

struct BankerDecisionResult {
    bool safe = false;
    bool granted = false;
    std::vector<std::size_t> safeSequence;
    std::string reason;
    uint64_t decisionTimeNs = 0;
};

class BankerAlgorithm {
public:
    BankerAlgorithm() = default;

    bool configure(const ResourceVector& totalResources,
                   const std::vector<std::string>& taskLabels,
                   const std::vector<ResourceVector>& maxDemand,
                   const std::vector<ResourceVector>& initialAllocation);

    BankerDecisionResult checkSafety() const;
    BankerDecisionResult requestResources(std::size_t taskIndex,
                                          const ResourceVector& request);
    bool releaseResources(std::size_t taskIndex, const ResourceVector& release);

    BankerSnapshot getSnapshot() const;

private:
    static bool lessOrEqual(const ResourceVector& lhs, const ResourceVector& rhs) noexcept;
    BankerDecisionResult runSafetyCheckInternal(const ResourceVector& workInit,
                                                const std::vector<ResourceVector>& allocMatrix,
                                                const std::vector<ResourceVector>& needMatrix) const;

    ResourceVector total_{};
    ResourceVector available_{};
    std::vector<std::string> taskLabels_;
    std::vector<ResourceVector> maxDemand_;
    std::vector<ResourceVector> allocation_;
    std::vector<ResourceVector> need_;
};

}  // namespace elevator::energy_maintenance
