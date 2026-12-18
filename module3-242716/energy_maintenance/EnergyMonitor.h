#pragma once

#include <array>
#include <cstdint>
#include <mutex>

#include "common/Config.h"
#include "common/ElevatorState.h"
#include "common/Types.h"

namespace elevator::energy_maintenance {

// Configurable simulation coefficients (software estimates only, not physical sensor readings)
struct EnergyCoefficients {
    double movingEnergyPerFloorKwh = 0.045;
    double movingEnergyPerSecondKwh = 0.012;
    double idleEnergyPerSecondKwh = 0.002;
    double doorOperationPerSecondKwh = 0.008;
};

struct ElevatorEnergyMetrics {
    char elevatorId = 'A';
    double totalEstimatedEnergyKwh = 0.0;
    double movingEnergyKwh = 0.0;
    double idleEnergyKwh = 0.0;
    double doorEnergyKwh = 0.0;

    uint64_t movementTimeMs = 0;
    uint64_t idleTimeMs = 0;
    uint64_t doorTimeMs = 0;
    uint64_t floorsTravelled = 0;
    uint64_t completedTrips = 0;
    uint64_t operatingCycles = 0;

    double energyPerTripKwh() const noexcept {
        return (completedTrips > 0)
                   ? (totalEstimatedEnergyKwh / static_cast<double>(completedTrips))
                   : 0.0;
    }

    double energyPerFloorKwh() const noexcept {
        return (floorsTravelled > 0)
                   ? (totalEstimatedEnergyKwh / static_cast<double>(floorsTravelled))
                   : 0.0;
    }
};

class EnergyMonitor {
public:
    explicit EnergyMonitor(EnergyCoefficients coefficients = EnergyCoefficients{});

    void setCoefficients(const EnergyCoefficients& coefficients);
    EnergyCoefficients coefficients() const;

    void recordActivity(char elevatorId,
                        ElevatorOperationalState state,
                        uint64_t durationMs,
                        uint32_t floorsMoved = 0,
                        uint32_t tripsCompleted = 0);

    void syncFromSnapshot(const ElevatorSnapshot& previousSnapshot,
                          const ElevatorSnapshot& currentSnapshot,
                          uint64_t elapsedMs);

    ElevatorEnergyMetrics getElevatorMetrics(char elevatorId) const;
    std::array<ElevatorEnergyMetrics, config::kElevatorCount> getAllMetrics() const;
    double totalBuildingEstimatedEnergyKwh() const;
    void reset();

private:
    int indexForId(char elevatorId) const noexcept;

    mutable std::mutex mutex_;
    EnergyCoefficients coefficients_;
    std::array<ElevatorEnergyMetrics, config::kElevatorCount> metrics_;
};

}  // namespace elevator::energy_maintenance
