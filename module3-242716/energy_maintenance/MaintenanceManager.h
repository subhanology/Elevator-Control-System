#pragma once

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "common/Config.h"
#include "common/Types.h"
#include "energy_maintenance/BankerAlgorithm.h"
#include "energy_maintenance/DeadlockDetector.h"

namespace elevator::energy_maintenance {

struct MaintenanceRecord {
    uint64_t maintenanceId = 0;
    char elevatorId = 'A';
    FaultType faultType = FaultType::NONE;
    int severity = 1;
    bool restrictsElevator = false;
    bool resolved = false;
    bool allocated = false;
    std::string technicianAssigned;
    std::string description;
    uint64_t createdAtMs = 0;
    uint64_t completedAtMs = 0;
};

inline const char* toString(FaultType fault) {
    switch (fault) {
        case FaultType::NONE:                return "NONE";
        case FaultType::DOOR_MALFUNCTION:    return "DOOR_MALFUNCTION";
        case FaultType::MOTOR_MALFUNCTION:   return "MOTOR_MALFUNCTION";
        case FaultType::SENSOR_MALFUNCTION:  return "SENSOR_MALFUNCTION";
        case FaultType::MAINTENANCE_WARNING: return "MAINTENANCE_WARNING";
    }
    return "UNKNOWN";
}

class MaintenanceManager {
public:
    MaintenanceManager();

    // Fault simulation & lifecycle
    uint64_t reportFault(char elevatorId,
                         FaultType faultType,
                         const std::string& description,
                         const std::string& technician = "Tech-1",
                         uint64_t timestampMs = 0);

    bool resolveFault(uint64_t maintenanceId, uint64_t completedTimestampMs = 0);
    bool isElevatorRestricted(char elevatorId) const;
    std::vector<MaintenanceRecord> getHistory() const;
    std::vector<MaintenanceRecord> getActiveFaults() const;

    // Resource management (Banker's Algorithm & Deadlock Detection)
    void startJobPool();
    bool configureResourcePool(const ResourceVector& totalResources,
                               const std::vector<std::string>& taskLabels,
                               const std::vector<ResourceVector>& maxDemand,
                               const std::vector<ResourceVector>& initialAllocation);

    BankerDecisionResult requestMaintenanceResources(std::size_t taskIndex,
                                                     const ResourceVector& request);
    bool releaseMaintenanceResources(std::size_t taskIndex, const ResourceVector& release);
    BankerSnapshot getResourceSnapshot() const;
    BankerDecisionResult checkResourceSafety() const;

    DeadlockDetectionResult runDeadlockDetection(
        const ResourceVector& available,
        const std::vector<std::string>& taskLabels,
        const std::vector<ResourceVector>& allocation,
        const std::vector<ResourceVector>& outstandingRequests) const;

private:
    static uint64_t currentMonotonicMs();
    static bool faultRequiresRestriction(FaultType faultType) noexcept;
    int indexForId(char elevatorId) const noexcept;
    void recomputeRestrictionsLocked();

    mutable std::mutex mutex_;
    uint64_t nextMaintenanceId_;
    std::array<bool, config::kElevatorCount> restricted_;
    std::vector<MaintenanceRecord> records_;
    BankerAlgorithm banker_;
    bool liveJobs_ = false;
    void scheduleLocked();
};

}  // namespace elevator::energy_maintenance
