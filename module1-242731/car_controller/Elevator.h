#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "car_controller/StopScheduler.h"
#include "common/Config.h"
#include "common/ElevatorState.h"
#include "common/Types.h"

namespace elevator::car_controller {

struct StopEntry {
    bool active = false;
    bool hasCabinDropoff = false;
    bool hasHallPickup = false;
    uint64_t hallRequestId = 0;
    Direction hallDirection = Direction::NONE;
    uint64_t queuedAtTick = 0;
};

class Elevator {
public:
    explicit Elevator(char id,
                      int initialFloor = config::kMinFloor,
                      int maxCapacity = config::kDefaultMaxCapacity);

    ErrorCode addCabinRequest(int destinationFloor);
    ErrorCode assignHallPickup(uint64_t requestId, int pickupFloor, Direction requestedDirection);

    ErrorCode boardPassengers(int count);
    ErrorCode alightPassengers(int count);

    void setAvailable(bool available);
    void setOutOfService(bool outOfService);
    void triggerEmergencyRecall();
    void setEmergencyStop(bool stopped);
    void clearEmergencyRecall();

    void setSchedulingAlgorithm(SchedulingAlgorithm algorithm) noexcept { algorithm_ = algorithm; }
    SchedulingAlgorithm schedulingAlgorithm() const noexcept { return algorithm_; }
    void setInitialDirection(Direction dir) noexcept { currentDirection_ = dir; }

    void tick();

    char id() const noexcept { return id_; }
    int currentFloor() const noexcept { return currentFloor_; }
    Direction currentDirection() const noexcept { return currentDirection_; }
    ElevatorOperationalState state() const noexcept { return state_; }
    DoorStatus doorStatus() const noexcept { return doorStatus_; }
    int occupancy() const noexcept { return occupancy_; }
    int maxCapacity() const noexcept { return maxCapacity_; }
    bool isAvailable() const noexcept { return available_; }
    bool isEmergencyRecallActive() const noexcept { return emergencyRecallActive_; }
    uint64_t totalDistanceTravelled() const noexcept { return totalDistanceTravelled_; }
    uint64_t completedTrips() const noexcept { return completedTrips_; }
    uint64_t estimatedMovementTimeMs() const noexcept { return estimatedMovementTimeMs_; }
    uint64_t totalStopWaitTicks() const noexcept { return totalStopWaitTicks_; }

    bool hasPendingStops() const noexcept;
    std::optional<int> selectNextTargetFloor() const;
    ElevatorSnapshot getSnapshot() const;
    
    void restoreFromSnapshot(const ElevatorSnapshot& snapshot);

    static bool isValidFloor(int floor) noexcept {
        return floor >= config::kMinFloor && floor <= config::kMaxFloor;
    }

private:
    std::array<bool, config::kMaxFloor + 1> buildActiveStopMask() const;
    void beginDoorOpeningSequence();
    void completeCurrentFloorStop();
    void updateDirectionForTarget(int targetFloor);
    void clearAllStops();

    char id_;
    int currentFloor_;
    Direction currentDirection_;
    ElevatorOperationalState state_;
    DoorStatus doorStatus_;
    SchedulingAlgorithm algorithm_;

    int occupancy_;
    int maxCapacity_;
    bool available_;
    bool emergencyRecallActive_;
    bool faultRestricted_ = false;
    bool emergencyStopped_ = false;

    std::array<StopEntry, config::kMaxFloor + 1> stops_{};

    uint64_t currentTick_;
    uint64_t totalStopWaitTicks_;
    uint64_t estimatedMovementTimeMs_;
    uint64_t totalDistanceTravelled_;
    uint64_t completedTrips_;
};

}  // namespace elevator::car_controller
