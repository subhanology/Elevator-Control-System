#include <array>
#include <cassert>
#include <iostream>

#include "car_controller/Elevator.h"
#include "common/Config.h"
#include "common/Types.h"

using namespace elevator;
using elevator::car_controller::Elevator;

static void testFloorValidation() {
    Elevator car('A', 1);
    assert(car.addCabinRequest(0) == ErrorCode::INVALID_FLOOR);
    assert(car.addCabinRequest(11) == ErrorCode::INVALID_FLOOR);
    assert(car.assignHallPickup(1, -1, Direction::UP) == ErrorCode::INVALID_FLOOR);
    assert(car.assignHallPickup(2, 15, Direction::DOWN) == ErrorCode::INVALID_FLOOR);
    assert(car.addCabinRequest(5) == ErrorCode::OK);
    std::cout << "[PASS] testFloorValidation\n";
}

static void testDiscreteFloorMovementAndDoorCycle() {
    Elevator car('A', 3);
    assert(car.addCabinRequest(7) == ErrorCode::OK);

    car.tick();
    assert(car.currentFloor() == 4);
    assert(car.state() == ElevatorOperationalState::MOVING_UP);
    assert(car.doorStatus() == DoorStatus::CLOSED);

    car.tick();
    assert(car.currentFloor() == 5);
    assert(car.doorStatus() == DoorStatus::CLOSED);

    car.tick();
    assert(car.currentFloor() == 6);
    assert(car.doorStatus() == DoorStatus::CLOSED);

    car.tick();
    assert(car.currentFloor() == 7);
    assert(car.totalDistanceTravelled() == 4);
    assert(car.doorStatus() == DoorStatus::OPENING);
    assert(car.state() == ElevatorOperationalState::DOOR_OPENING);

    car.tick();
    assert(car.currentFloor() == 7);
    assert(car.doorStatus() == DoorStatus::OPEN);
    assert(car.state() == ElevatorOperationalState::DOOR_OPEN);
    assert(car.completedTrips() == 1);

    car.tick();
    assert(car.currentFloor() == 7);
    assert(car.doorStatus() == DoorStatus::CLOSING);
    assert(car.state() == ElevatorOperationalState::DOOR_CLOSING);

    car.tick();
    assert(car.currentFloor() == 7);
    assert(car.doorStatus() == DoorStatus::CLOSED);
    assert(car.state() == ElevatorOperationalState::IDLE);

    std::cout << "[PASS] testDiscreteFloorMovementAndDoorCycle\n";
}

static void testCapacityHandling() {
    Elevator car('B', 1, 8);
    assert(car.boardPassengers(5) == ErrorCode::OK);
    assert(car.occupancy() == 5);

    assert(car.boardPassengers(3) == ErrorCode::OK);
    assert(car.occupancy() == 8);

    assert(car.boardPassengers(1) == ErrorCode::CAPACITY_EXCEEDED);
    assert(car.occupancy() == 8);
    assert(car.assignHallPickup(50, 4, Direction::UP) == ErrorCode::CAPACITY_EXCEEDED);

    assert(car.alightPassengers(4) == ErrorCode::OK);
    assert(car.occupancy() == 4);
    assert(car.alightPassengers(5) == ErrorCode::INVALID_COUNT);
    assert(car.assignHallPickup(50, 4, Direction::UP) == ErrorCode::OK);

    std::cout << "[PASS] testCapacityHandling\n";
}

static void testAvailabilityAndEmergencyRecall() {
    Elevator car('C', 6);
    car.setOutOfService(true);
    assert(!car.isAvailable());
    assert(car.addCabinRequest(9) == ErrorCode::ELEVATOR_UNAVAILABLE);
    assert(car.assignHallPickup(10, 4, Direction::DOWN) == ErrorCode::ELEVATOR_UNAVAILABLE);

    car.setOutOfService(false);
    assert(car.isAvailable());
    assert(car.addCabinRequest(9) == ErrorCode::OK);
    car.tick();
    assert(car.currentFloor() == 7);

    car.triggerEmergencyRecall();
    assert(car.isEmergencyRecallActive());
    assert(!car.isAvailable());
    assert(car.addCabinRequest(10) == ErrorCode::ELEVATOR_UNAVAILABLE);

    for (int i = 0; i < 12; ++i) {
        car.tick();
    }
    assert(car.currentFloor() == config::kMinFloor);
    assert(car.doorStatus() == DoorStatus::CLOSED);
    assert(car.state() == ElevatorOperationalState::EMERGENCY_RECALL);

    std::cout << "[PASS] testAvailabilityAndEmergencyRecall\n";
}

static void testThreeElevatorsIndependentHeadlessSimulation() {
    std::array<Elevator, 3> cars = {
        Elevator('A', 1),
        Elevator('B', 4),
        Elevator('C', 9)
    };

    assert(cars[0].addCabinRequest(5) == ErrorCode::OK);
    assert(cars[1].assignHallPickup(201, 2, Direction::UP) == ErrorCode::OK);
    assert(cars[2].addCabinRequest(6) == ErrorCode::OK);

    for (int step = 0; step < 15; ++step) {
        for (auto& c : cars) {
            c.tick();
        }
    }

    assert(cars[0].currentFloor() == 5 && cars[0].state() == ElevatorOperationalState::IDLE);
    assert(cars[1].currentFloor() == 2 && cars[1].state() == ElevatorOperationalState::IDLE);
    assert(cars[2].currentFloor() == 6 && cars[2].state() == ElevatorOperationalState::IDLE);

    std::cout << "[PASS] testThreeElevatorsIndependentHeadlessSimulation\n";
}

int main() {
    testFloorValidation();
    testDiscreteFloorMovementAndDoorCycle();
    testCapacityHandling();
    testAvailabilityAndEmergencyRecall();
    testThreeElevatorsIndependentHeadlessSimulation();
    std::cout << "\nAll Phase 2 unit tests passed!\n";
    return 0;
}
