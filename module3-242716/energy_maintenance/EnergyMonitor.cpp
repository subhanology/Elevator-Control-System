#include "energy_maintenance/EnergyMonitor.h"

namespace elevator::energy_maintenance {

EnergyMonitor::EnergyMonitor(EnergyCoefficients coefficients)
    : coefficients_(coefficients) {
    reset();
}

int EnergyMonitor::indexForId(char elevatorId) const noexcept {
    for (std::size_t i = 0; i < config::kElevatorIds.size(); ++i) {
        if (config::kElevatorIds[i] == elevatorId) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void EnergyMonitor::setCoefficients(const EnergyCoefficients& coefficients) {
    std::lock_guard<std::mutex> lock(mutex_);
    coefficients_ = coefficients;
}

EnergyCoefficients EnergyMonitor::coefficients() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return coefficients_;
}

void EnergyMonitor::recordActivity(char elevatorId,
                                   ElevatorOperationalState state,
                                   uint64_t durationMs,
                                   uint32_t floorsMoved,
                                   uint32_t tripsCompleted) {
    std::lock_guard<std::mutex> lock(mutex_);
    const int idx = indexForId(elevatorId);
    if (idx < 0) {
        return;
    }

    auto& m = metrics_[idx];
    const double seconds = static_cast<double>(durationMs) / 1000.0;

    if (floorsMoved > 0 ||
        state == ElevatorOperationalState::MOVING_UP ||
        state == ElevatorOperationalState::MOVING_DOWN ||
        state == ElevatorOperationalState::EMERGENCY_RECALL) {
        const double addedMoveEnergy =
            (static_cast<double>(floorsMoved) * coefficients_.movingEnergyPerFloorKwh) +
            (seconds * coefficients_.movingEnergyPerSecondKwh);
        m.movingEnergyKwh += addedMoveEnergy;
        m.totalEstimatedEnergyKwh += addedMoveEnergy;
        m.movementTimeMs += durationMs;
        m.floorsTravelled += floorsMoved;
        m.operatingCycles += 1;
    } else if (state == ElevatorOperationalState::DOOR_OPENING ||
               state == ElevatorOperationalState::DOOR_OPEN ||
               state == ElevatorOperationalState::DOOR_CLOSING) {
        const double addedDoorEnergy = seconds * coefficients_.doorOperationPerSecondKwh;
        m.doorEnergyKwh += addedDoorEnergy;
        m.totalEstimatedEnergyKwh += addedDoorEnergy;
        m.doorTimeMs += durationMs;
        m.operatingCycles += 1;
    } else if (state == ElevatorOperationalState::IDLE ||
               state == ElevatorOperationalState::WAITING) {
        const double addedIdleEnergy = seconds * coefficients_.idleEnergyPerSecondKwh;
        m.idleEnergyKwh += addedIdleEnergy;
        m.totalEstimatedEnergyKwh += addedIdleEnergy;
        m.idleTimeMs += durationMs;
    }

    m.completedTrips += tripsCompleted;
}

void EnergyMonitor::syncFromSnapshot(const ElevatorSnapshot& previousSnapshot,
                                     const ElevatorSnapshot& currentSnapshot,
                                     uint64_t elapsedMs) {
    const uint32_t deltaFloors =
        (currentSnapshot.totalDistanceTravelled >= previousSnapshot.totalDistanceTravelled)
            ? static_cast<uint32_t>(
                  currentSnapshot.totalDistanceTravelled - previousSnapshot.totalDistanceTravelled)
            : 0;

    const uint32_t deltaTrips =
        (currentSnapshot.completedTrips >= previousSnapshot.completedTrips)
            ? static_cast<uint32_t>(
                  currentSnapshot.completedTrips - previousSnapshot.completedTrips)
            : 0;

    recordActivity(currentSnapshot.elevatorId,
                   currentSnapshot.state,
                   elapsedMs,
                   deltaFloors,
                   deltaTrips);
}

ElevatorEnergyMetrics EnergyMonitor::getElevatorMetrics(char elevatorId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const int idx = indexForId(elevatorId);
    if (idx < 0) {
        return ElevatorEnergyMetrics{};
    }
    return metrics_[idx];
}

std::array<ElevatorEnergyMetrics, config::kElevatorCount> EnergyMonitor::getAllMetrics() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return metrics_;
}

double EnergyMonitor::totalBuildingEstimatedEnergyKwh() const {
    std::lock_guard<std::mutex> lock(mutex_);
    double sum = 0.0;
    for (const auto& m : metrics_) {
        sum += m.totalEstimatedEnergyKwh;
    }
    return sum;
}

void EnergyMonitor::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (std::size_t i = 0; i < config::kElevatorCount; ++i) {
        metrics_[i] = ElevatorEnergyMetrics{};
        metrics_[i].elevatorId = config::kElevatorIds[i];
    }
}

}  // namespace elevator::energy_maintenance
