#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>
#include <vector>

#include "car_controller/CarController.h"
#include "car_controller/StopScheduler.h"
#include "common/Types.h"

using namespace elevator;
using namespace elevator::car_controller;

static void testScanVsLookDifference() {
    // Start at Floor 5 moving UP with stops at 7 and 3:
    // SCAN sweeps 5 -> 7 -> 10 (boundary) -> 3 = 5 + 7 = 12 floors.
    // LOOK sweeps 5 -> 7 -> 3 = 2 + 4 = 6 floors.
    const std::vector<int> stops = {7, 3};
    const auto scan =
        StopScheduler::evaluateWorkload(SchedulingAlgorithm::SCAN, 5, Direction::UP, stops);
    const auto look =
        StopScheduler::evaluateWorkload(SchedulingAlgorithm::LOOK, 5, Direction::UP, stops);

    assert(scan.completedStops == 2);
    assert(look.completedStops == 2);
    assert(scan.totalTravelDistance == 12);
    assert(look.totalTravelDistance == 6);
    assert(look.totalMovementTimeMs < scan.totalMovementTimeMs);
    std::cout << "[PASS] testScanVsLookDifference (SCAN=" << scan.totalTravelDistance
              << " vs LOOK=" << look.totalTravelDistance << " floors)\n";
}

static void testMultithreadedCabinRequests() {
    CarController controller(10, 8);
    assert(controller.start());
    assert(controller.configuredMovementStackSize() >= CarController::kCustomThreadStackBytes);
    assert(controller.configuredDoorStackSize() >= CarController::kCustomThreadStackBytes);

    assert(controller.submitCabinRequest('A', 6) == ErrorCode::OK);
    assert(controller.submitCabinRequest('A', 3) == ErrorCode::OK);
    assert(controller.submitCabinRequest('B', 9) == ErrorCode::OK);
    assert(controller.submitCabinRequest('C', 4) == ErrorCode::OK);
    assert(controller.submitCabinRequest('Z', 5) == ErrorCode::INVALID_ELEVATOR);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!controller.allElevatorsIdle() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }

    assert(controller.allElevatorsIdle());
    const auto snapA = controller.getElevatorSnapshot('A');
    const auto snapB = controller.getElevatorSnapshot('B');
    const auto snapC = controller.getElevatorSnapshot('C');

    assert(snapA.completedTrips == 2);
    assert(snapB.currentFloor == 9 && snapB.completedTrips == 1);
    assert(snapC.currentFloor == 4 && snapC.completedTrips == 1);

    controller.stop();
    assert(!controller.isRunning());
    std::cout << "[PASS] testMultithreadedCabinRequests\n";
}

int main() {
    testScanVsLookDifference();
    testMultithreadedCabinRequests();
    std::cout << "\nAll Phase 3 Car Controller tests passed!\n";
    return 0;
}
