#include "car_controller/Elevator.h"

#include <stdexcept>

namespace elevator::car_controller {

Elevator::Elevator(char id, int initialFloor, int maxCapacity)
    : id_(id),
      currentFloor_(isValidFloor(initialFloor) ? initialFloor : config::kMinFloor),
      currentDirection_(Direction::NONE),
      state_(ElevatorOperationalState::IDLE),
      doorStatus_(DoorStatus::CLOSED),
      algorithm_(SchedulingAlgorithm::LOOK),
      occupancy_(0),
      maxCapacity_(maxCapacity > 0 ? maxCapacity : config::kDefaultMaxCapacity),
      available_(true),
      emergencyRecallActive_(false),
      currentTick_(0),
      totalStopWaitTicks_(0),
      estimatedMovementTimeMs_(0),
      totalDistanceTravelled_(0),
      completedTrips_(0) {}

ErrorCode Elevator::addCabinRequest(int destinationFloor) {
    if (!isValidFloor(destinationFloor)) {
        return ErrorCode::INVALID_FLOOR;
    }
    if (!available_ || state_ == ElevatorOperationalState::OUT_OF_SERVICE || emergencyRecallActive_) {
        return ErrorCode::ELEVATOR_UNAVAILABLE;
    }

    if (!stops_[destinationFloor].active) {
        stops_[destinationFloor].queuedAtTick = currentTick_;
    }
    stops_[destinationFloor].active = true;
    stops_[destinationFloor].hasCabinDropoff = true;

    if (destinationFloor == currentFloor_ &&
        (state_ == ElevatorOperationalState::IDLE || state_ == ElevatorOperationalState::WAITING)) {
        beginDoorOpeningSequence();
        return ErrorCode::OK;
    }

    if (state_ == ElevatorOperationalState::IDLE || state_ == ElevatorOperationalState::WAITING) {
        updateDirectionForTarget(destinationFloor);
    }
    return ErrorCode::OK;
}

ErrorCode Elevator::assignHallPickup(uint64_t requestId,
                                     int pickupFloor,
                                     Direction requestedDirection) {
    if (!isValidFloor(pickupFloor)) {
        return ErrorCode::INVALID_FLOOR;
    }
    if (!available_ || state_ == ElevatorOperationalState::OUT_OF_SERVICE || emergencyRecallActive_) {
        return ErrorCode::ELEVATOR_UNAVAILABLE;
    }
    if (occupancy_ >= maxCapacity_) {
        return ErrorCode::CAPACITY_EXCEEDED;
    }

    if (!stops_[pickupFloor].active) {
        stops_[pickupFloor].queuedAtTick = currentTick_;
    }
    stops_[pickupFloor].active = true;
    stops_[pickupFloor].hasHallPickup = true;
    stops_[pickupFloor].hallRequestId = requestId;
    stops_[pickupFloor].hallDirection = requestedDirection;

    if (pickupFloor == currentFloor_ &&
        (state_ == ElevatorOperationalState::IDLE || state_ == ElevatorOperationalState::WAITING)) {
        beginDoorOpeningSequence();
        return ErrorCode::OK;
    }

    if (state_ == ElevatorOperationalState::IDLE || state_ == ElevatorOperationalState::WAITING) {
        updateDirectionForTarget(pickupFloor);
    }
    return ErrorCode::OK;
}

ErrorCode Elevator::boardPassengers(int count) {
    if (count <= 0) {
        return ErrorCode::INVALID_COUNT;
    }
    if (occupancy_ + count > maxCapacity_) {
        return ErrorCode::CAPACITY_EXCEEDED;
    }
    occupancy_ += count;
    return ErrorCode::OK;
}

ErrorCode Elevator::alightPassengers(int count) {
    if (count <= 0 || count > occupancy_) {
        return ErrorCode::INVALID_COUNT;
    }
    occupancy_ -= count;
    return ErrorCode::OK;
}

void Elevator::setAvailable(bool available) {
    available_ = available;
    if (!available_ && state_ == ElevatorOperationalState::IDLE) {
        state_ = ElevatorOperationalState::OUT_OF_SERVICE;
    } else if (available_ && state_ == ElevatorOperationalState::OUT_OF_SERVICE && !emergencyRecallActive_) {
        state_ = ElevatorOperationalState::IDLE;
    }
}

void Elevator::setEmergencyStop(bool stopped) {
    emergencyStopped_ = stopped;
    setOutOfService(faultRestricted_);
}

void Elevator::setOutOfService(bool outOfService) {
    faultRestricted_ = outOfService;
    if (faultRestricted_ || emergencyStopped_) {
        available_ = false;
        clearAllStops();
        currentDirection_ = Direction::NONE;
        if (doorStatus_ == DoorStatus::CLOSED) {
            state_ = ElevatorOperationalState::OUT_OF_SERVICE;
        }
    } else if (emergencyRecallActive_) {
        // Clearing the last restriction resumes a suspended recall.
        triggerEmergencyRecall();
    } else {
        available_ = true;
        if (doorStatus_ == DoorStatus::CLOSED) {
            state_ = ElevatorOperationalState::IDLE;
        }
    }
}

void Elevator::triggerEmergencyRecall() {
    if (emergencyRecallActive_ && state_ != ElevatorOperationalState::OUT_OF_SERVICE) return;
    emergencyRecallActive_ = true;
    available_ = false;
    clearAllStops();
    if (faultRestricted_ || emergencyStopped_) {
        state_ = ElevatorOperationalState::OUT_OF_SERVICE;
        currentDirection_ = Direction::NONE;
        return;
    }

    if (currentFloor_ == config::kMinFloor && doorStatus_ == DoorStatus::CLOSED) {
        currentDirection_ = Direction::NONE;
        state_ = ElevatorOperationalState::EMERGENCY_RECALL;
        return;
    }

    stops_[config::kMinFloor].active = true;
    stops_[config::kMinFloor].hasCabinDropoff = true;
    stops_[config::kMinFloor].queuedAtTick = currentTick_;
    state_ = ElevatorOperationalState::EMERGENCY_RECALL;

    if (doorStatus_ == DoorStatus::CLOSED) {
        currentDirection_ = (currentFloor_ > config::kMinFloor) ? Direction::DOWN : Direction::NONE;
    }
}

void Elevator::clearEmergencyRecall() {
    emergencyRecallActive_ = false;
    available_ = !faultRestricted_ && !emergencyStopped_;
    clearAllStops();
    currentDirection_ = Direction::NONE;
    if (doorStatus_ == DoorStatus::CLOSED) {
        state_ = available_ ? ElevatorOperationalState::IDLE : ElevatorOperationalState::OUT_OF_SERVICE;
    }
}

void Elevator::tick() {
    ++currentTick_;

    if (doorStatus_ == DoorStatus::OPENING) {
        doorStatus_ = DoorStatus::OPEN;
        state_ = ElevatorOperationalState::DOOR_OPEN;
        completeCurrentFloorStop();
        return;
    }

    if (doorStatus_ == DoorStatus::OPEN) {
        doorStatus_ = DoorStatus::CLOSING;
        state_ = ElevatorOperationalState::DOOR_CLOSING;
        return;
    }

    if (doorStatus_ == DoorStatus::CLOSING) {
        doorStatus_ = DoorStatus::CLOSED;
        if (faultRestricted_ || emergencyStopped_) {
            state_ = ElevatorOperationalState::OUT_OF_SERVICE;
            currentDirection_ = Direction::NONE;
            return;
        }
        if (emergencyRecallActive_) {
            state_ = ElevatorOperationalState::EMERGENCY_RECALL;
            if (currentFloor_ == config::kMinFloor) {
                currentDirection_ = Direction::NONE;
                clearAllStops();
                return;
            }
        } else if (!available_) {
            state_ = ElevatorOperationalState::OUT_OF_SERVICE;
            currentDirection_ = Direction::NONE;
            return;
        } else {
            state_ = hasPendingStops() ? ElevatorOperationalState::WAITING : ElevatorOperationalState::IDLE;
            if (!hasPendingStops()) currentDirection_ = Direction::NONE;
        }
        return;
    }

    if (doorStatus_ != DoorStatus::CLOSED) {
        throw std::logic_error("Safety invariant violated: attempted movement with open doors");
    }

    if (state_ == ElevatorOperationalState::OUT_OF_SERVICE) {
        currentDirection_ = Direction::NONE;
        return;
    }

    if (emergencyRecallActive_) {
        if (currentFloor_ > config::kMinFloor) {
            currentDirection_ = Direction::DOWN;
            state_ = ElevatorOperationalState::EMERGENCY_RECALL;
            --currentFloor_;
            ++totalDistanceTravelled_;
            estimatedMovementTimeMs_ += static_cast<uint64_t>(config::kFloorTravelTickMs);

            if (currentFloor_ == config::kMinFloor) {
                currentDirection_ = Direction::NONE;
                beginDoorOpeningSequence();
            }
        } else {
            currentDirection_ = Direction::NONE;
            state_ = ElevatorOperationalState::EMERGENCY_RECALL;
            clearAllStops();
        }
        return;
    }

    if (stops_[currentFloor_].active) {
        beginDoorOpeningSequence();
        return;
    }

    const auto mask = buildActiveStopMask();
    const ScheduleDecision decision =
        StopScheduler::decideNextStep(currentFloor_, currentDirection_, mask, algorithm_);

    if (!decision.targetFloor.has_value()) {
        currentDirection_ = Direction::NONE;
        state_ = ElevatorOperationalState::IDLE;
        return;
    }

    currentDirection_ = decision.effectiveDirection;
    const int targetFloor = *decision.targetFloor;

    if (targetFloor > currentFloor_) {
        currentDirection_ = Direction::UP;
        state_ = ElevatorOperationalState::MOVING_UP;
        ++currentFloor_;
        ++totalDistanceTravelled_;
        estimatedMovementTimeMs_ += static_cast<uint64_t>(config::kFloorTravelTickMs);
    } else if (targetFloor < currentFloor_) {
        currentDirection_ = Direction::DOWN;
        state_ = ElevatorOperationalState::MOVING_DOWN;
        --currentFloor_;
        ++totalDistanceTravelled_;
        estimatedMovementTimeMs_ += static_cast<uint64_t>(config::kFloorTravelTickMs);
    }

    if (stops_[currentFloor_].active) {
        beginDoorOpeningSequence();
    }
}

bool Elevator::hasPendingStops() const noexcept {
    for (int f = config::kMinFloor; f <= config::kMaxFloor; ++f) {
        if (stops_[f].active) {
            return true;
        }
    }
    return false;
}

std::optional<int> Elevator::selectNextTargetFloor() const {
    const auto mask = buildActiveStopMask();
    return StopScheduler::decideNextStep(currentFloor_, currentDirection_, mask, algorithm_)
        .targetFloor;
}

ElevatorSnapshot Elevator::getSnapshot() const {
    ElevatorSnapshot snap{};
    snap.elevatorId = id_;
    snap.currentFloor = currentFloor_;
    snap.currentDirection = currentDirection_;
    snap.state = state_;
    snap.doorStatus = doorStatus_;
    snap.occupancy = occupancy_;
    snap.maxCapacity = maxCapacity_;
    snap.available = available_;
    snap.emergencyRecallActive = emergencyRecallActive_;
    snap.activeAlgorithm = algorithm_;

    const auto nextOpt = selectNextTargetFloor();
    snap.nextTargetFloor = nextOpt.value_or(0);

    int count = 0;
    for (int f = config::kMinFloor; f <= config::kMaxFloor; ++f) {
        snap.pendingStops[f] = stops_[f].active;
        if (stops_[f].active) {
            ++count;
        }
    }
    snap.pendingStopCount = count;
    snap.estimatedMovementTimeMs = estimatedMovementTimeMs_;
    snap.totalDistanceTravelled = totalDistanceTravelled_;
    snap.completedTrips = completedTrips_;
    return snap;
}

void Elevator::restoreFromSnapshot(const ElevatorSnapshot& snapshot) {
    if (snapshot.elevatorId != id_ || !isValidFloor(snapshot.currentFloor)) {
        return;
    }

    currentFloor_ = snapshot.currentFloor;
    currentDirection_ = Direction::NONE;
    state_ = ElevatorOperationalState::IDLE;
    doorStatus_ = DoorStatus::CLOSED;

    occupancy_ = 0;
    maxCapacity_ = snapshot.maxCapacity > 0
                       ? snapshot.maxCapacity
                       : config::kDefaultMaxCapacity;

    available_ = true;
    emergencyRecallActive_ = false;

    totalDistanceTravelled_ = snapshot.totalDistanceTravelled;
    completedTrips_ = snapshot.completedTrips;

    estimatedMovementTimeMs_ = 0;
    currentTick_ = 0;
    totalStopWaitTicks_ = 0;

    clearAllStops();
}

std::array<bool, config::kMaxFloor + 1> Elevator::buildActiveStopMask() const {
    std::array<bool, config::kMaxFloor + 1> mask{};
    for (int f = config::kMinFloor; f <= config::kMaxFloor; ++f) {
        mask[f] = stops_[f].active;
    }
    return mask;
}

void Elevator::beginDoorOpeningSequence() {
    doorStatus_ = DoorStatus::OPENING;
    state_ = ElevatorOperationalState::DOOR_OPENING;
}

void Elevator::completeCurrentFloorStop() {
    if (stops_[currentFloor_].active) {
        if (currentTick_ >= stops_[currentFloor_].queuedAtTick) {
            totalStopWaitTicks_ += (currentTick_ - stops_[currentFloor_].queuedAtTick);
        }
        stops_[currentFloor_] = StopEntry{};
        if (!emergencyRecallActive_) ++completedTrips_;
    }
}

void Elevator::updateDirectionForTarget(int targetFloor) {
    if (targetFloor > currentFloor_) {
        currentDirection_ = Direction::UP;
        state_ = ElevatorOperationalState::MOVING_UP;
    } else if (targetFloor < currentFloor_) {
        currentDirection_ = Direction::DOWN;
        state_ = ElevatorOperationalState::MOVING_DOWN;
    } else {
        currentDirection_ = Direction::NONE;
    }
}

void Elevator::clearAllStops() {
    for (int f = config::kMinFloor; f <= config::kMaxFloor; ++f) {
        stops_[f] = StopEntry{};
    }
}

}  // namespace elevator::car_controller
