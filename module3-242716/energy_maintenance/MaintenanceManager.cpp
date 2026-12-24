#include "energy_maintenance/MaintenanceManager.h"

#include <chrono>

namespace elevator::energy_maintenance {

MaintenanceManager::MaintenanceManager()
    : nextMaintenanceId_(1),
      restricted_{false, false, false} {}

uint64_t MaintenanceManager::currentMonotonicMs() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

bool MaintenanceManager::faultRequiresRestriction(FaultType faultType) noexcept {
    switch (faultType) {
        case FaultType::DOOR_MALFUNCTION:
        case FaultType::MOTOR_MALFUNCTION:
        case FaultType::SENSOR_MALFUNCTION:
            return true;
        case FaultType::MAINTENANCE_WARNING:
        case FaultType::NONE:
            return false;
    }
    return false;
}

int MaintenanceManager::indexForId(char elevatorId) const noexcept {
    for (std::size_t i = 0; i < config::kElevatorIds.size(); ++i) {
        if (config::kElevatorIds[i] == elevatorId) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void MaintenanceManager::startJobPool() {
    std::lock_guard<std::mutex> lock(mutex_);
    // One repair per car and two complete sets of technician, bay and kit.
    liveJobs_ = banker_.configure({2,2,2}, {"A","B","C"},
        {{1,1,1},{1,1,1},{1,1,1}}, {{0,0,0},{0,0,0},{0,0,0}});
    scheduleLocked();
}

void MaintenanceManager::scheduleLocked() {
    if (!liveJobs_) return;
    for (auto& rec : records_) {
        if (rec.resolved || rec.allocated) continue;
        const auto idx = indexForId(rec.elevatorId);
        rec.allocated = banker_.requestResources(idx, {1,1,1}).granted;
        rec.technicianAssigned = rec.allocated ? "In service" : "Waiting for resources";
    }
}

void MaintenanceManager::recomputeRestrictionsLocked() {
    restricted_ = {false, false, false};
    for (const auto& rec : records_) {
        if (!rec.resolved && rec.restrictsElevator) {
            const int idx = indexForId(rec.elevatorId);
            if (idx >= 0) {
                restricted_[idx] = true;
            }
        }
    }
}

uint64_t MaintenanceManager::reportFault(char elevatorId,
                                         FaultType faultType,
                                         const std::string& description,
                                         const std::string& technician,
                                         uint64_t timestampMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    const int idx = indexForId(elevatorId);
    if (idx < 0 || faultType == FaultType::NONE) {
        return 0;
    }

    MaintenanceRecord rec{};
    rec.maintenanceId = nextMaintenanceId_++;
    rec.elevatorId = elevatorId;
    rec.faultType = faultType;
    rec.restrictsElevator = faultRequiresRestriction(faultType);
    rec.severity = rec.restrictsElevator ? 3 : 1;
    rec.resolved = false;
    rec.technicianAssigned = technician;
    rec.description = description;
    rec.createdAtMs = (timestampMs > 0) ? timestampMs : currentMonotonicMs();

    records_.push_back(rec);
    scheduleLocked();
    recomputeRestrictionsLocked();
    return rec.maintenanceId;
}

bool MaintenanceManager::resolveFault(uint64_t maintenanceId,
                                      uint64_t completedTimestampMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& rec : records_) {
        if (rec.maintenanceId == maintenanceId && !rec.resolved) {
            if (liveJobs_ && (!rec.allocated ||
                !banker_.releaseResources(indexForId(rec.elevatorId), {1,1,1}))) return false;
            rec.allocated = false;
            rec.resolved = true;
            scheduleLocked();
            rec.completedAtMs =
                (completedTimestampMs > 0) ? completedTimestampMs : currentMonotonicMs();
            recomputeRestrictionsLocked();
            return true;
        }
    }
    return false;
}

bool MaintenanceManager::isElevatorRestricted(char elevatorId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const int idx = indexForId(elevatorId);
    if (idx < 0) {
        return false;
    }
    return restricted_[idx];
}

std::vector<MaintenanceRecord> MaintenanceManager::getHistory() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return records_;
}

std::vector<MaintenanceRecord> MaintenanceManager::getActiveFaults() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<MaintenanceRecord> active;
    for (const auto& rec : records_) {
        if (!rec.resolved) {
            active.push_back(rec);
        }
    }
    return active;
}

bool MaintenanceManager::configureResourcePool(
    const ResourceVector& totalResources,
    const std::vector<std::string>& taskLabels,
    const std::vector<ResourceVector>& maxDemand,
    const std::vector<ResourceVector>& initialAllocation) {
    std::lock_guard<std::mutex> lock(mutex_);
    return banker_.configure(totalResources, taskLabels, maxDemand, initialAllocation);
}

BankerDecisionResult MaintenanceManager::requestMaintenanceResources(
    std::size_t taskIndex,
    const ResourceVector& request) {
    std::lock_guard<std::mutex> lock(mutex_);
    return banker_.requestResources(taskIndex, request);
}

bool MaintenanceManager::releaseMaintenanceResources(
    std::size_t taskIndex,
    const ResourceVector& release) {
    std::lock_guard<std::mutex> lock(mutex_);
    return banker_.releaseResources(taskIndex, release);
}

BankerSnapshot MaintenanceManager::getResourceSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return banker_.getSnapshot();
}

BankerDecisionResult MaintenanceManager::checkResourceSafety() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return banker_.checkSafety();
}

DeadlockDetectionResult MaintenanceManager::runDeadlockDetection(
    const ResourceVector& available,
    const std::vector<std::string>& taskLabels,
    const std::vector<ResourceVector>& allocation,
    const std::vector<ResourceVector>& outstandingRequests) const {
    return DeadlockDetector::detect(available, taskLabels, allocation, outstandingRequests);
}

}  // namespace elevator::energy_maintenance
