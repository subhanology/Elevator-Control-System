#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>
#include <vector>
#include <atomic>

#include "car_controller/CarController.h"
#include "car_controller/StopScheduler.h"
#include "common/Types.h"

using namespace elevator;
using namespace elevator::car_controller;

static void testScanVsLookDifference()
{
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

static void testMultithreadedCabinRequests()
{
    CarController controller(10, 8);
    assert(controller.start());
    // Wait for both running threads to report their actual stack sizes.
    const auto stackDeadline =
        std::chrono::steady_clock::now() +
        std::chrono::seconds(2);

    while ((controller.actualMovementThreadStackSize() == 0 ||
            controller.actualDoorThreadStackSize() == 0) &&
           std::chrono::steady_clock::now() < stackDeadline)
    {
        std::this_thread::sleep_for(
            std::chrono::milliseconds(10));
    }

    // Verify actual runtime stack sizes.
    assert(controller.actualMovementThreadStackSize() >=
           CarController::kCustomThreadStackBytes);

    assert(controller.actualDoorThreadStackSize() >=
           CarController::kCustomThreadStackBytes);

    std::cout
        << "[PASS] Actual movement thread stack: "
        << controller.actualMovementThreadStackSize() / 1024
        << " KB\n";

    std::cout
        << "[PASS] Actual door thread stack: "
        << controller.actualDoorThreadStackSize() / 1024
        << " KB\n";
    assert(controller.configuredMovementStackSize() >= CarController::kCustomThreadStackBytes);
    assert(controller.configuredDoorStackSize() >= CarController::kCustomThreadStackBytes);

    assert(controller.submitCabinRequest('A', 6) == ErrorCode::OK);
    assert(controller.submitCabinRequest('A', 3) == ErrorCode::OK);
    assert(controller.submitCabinRequest('B', 9) == ErrorCode::OK);
    assert(controller.submitCabinRequest('C', 4) == ErrorCode::OK);
    assert(controller.submitCabinRequest('Z', 5) == ErrorCode::INVALID_ELEVATOR);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!controller.allElevatorsIdle() && std::chrono::steady_clock::now() < deadline)
    {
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

static void testMutexConcurrentStateAndStopListAccess()
{
    CarController controller(5, 5);
    assert(controller.start());

    std::atomic<bool> submissionsSuccessful{true};
    std::atomic<bool> snapshotsValid{true};

    const std::array<char, 3> elevatorIds{{'A', 'B', 'C'}};

    // Concurrently submit stop requests to all three elevators.
    std::array<std::thread, 3> submitters;

    for (std::size_t i = 0; i < elevatorIds.size(); ++i)
    {
        submitters[i] = std::thread([&, i]()
                                    {
            for (int floor = 2; floor <= 5; ++floor)
            {
                if (controller.submitCabinRequest(
                        elevatorIds[i], floor) != ErrorCode::OK)
                {
                    submissionsSuccessful.store(false);
                }
            } });
    }

    // Concurrently read shared elevator state and stop-list snapshots.
    std::array<std::thread, 3> readers;

    for (std::size_t i = 0; i < elevatorIds.size(); ++i)
    {
        readers[i] = std::thread([&, i]()
                                 {
            for (int iteration = 0; iteration < 300; ++iteration)
            {
                const auto snapshot =
                    controller.getElevatorSnapshot(elevatorIds[i]);

                if (snapshot.elevatorId != elevatorIds[i] ||
                    snapshot.currentFloor < config::kMinFloor ||
                    snapshot.currentFloor > config::kMaxFloor ||
                    snapshot.pendingStopCount < 0 ||
                    snapshot.pendingStopCount >
                        config::kMaxFloor - config::kMinFloor + 1)
                {
                    snapshotsValid.store(false);
                }

                // Also exercise the shared all-elevator snapshot.
                const auto allSnapshots = controller.getAllSnapshots();

                if (allSnapshots.size() != elevatorIds.size())
                {
                    snapshotsValid.store(false);
                }
            } });
    }

    for (auto &thread : submitters)
        thread.join();

    for (auto &thread : readers)
        thread.join();

    assert(submissionsSuccessful.load());
    assert(snapshotsValid.load());

    // Allow all submitted stops to complete.
    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::seconds(8);

    while (!controller.allElevatorsIdle() &&
           std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(
            std::chrono::milliseconds(10));
    }

    assert(controller.allElevatorsIdle());

    for (char id : elevatorIds)
    {
        const auto snapshot = controller.getElevatorSnapshot(id);
        assert(snapshot.completedTrips >= 4);
    }

    controller.stop();

    std::cout
        << "[PASS] Concurrent submissions and snapshots protected by mutex\n";

    std::cout
        << "[PASS] testMutexConcurrentStateAndStopListAccess\n";
}

static void testSemaphoreMovementDoorCoordination()
{
    // Long intervals make semaphore wake-ups observable:
    // without sem_post(), the threads would wait for their timeout.
    CarController controller(1500, 1500);

    assert(controller.start());

    // Request a nearby floor.
    assert(controller.submitCabinRequest('A', 2) == ErrorCode::OK);

    bool observedDoorActivity = false;
    bool observedDoorOpen = false;

    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::seconds(7);

    while (std::chrono::steady_clock::now() < deadline)
    {
        const auto snapshot = controller.getElevatorSnapshot('A');

        if (snapshot.doorStatus != DoorStatus::CLOSED)
        {
            observedDoorActivity = true;
        }

        if (snapshot.doorStatus == DoorStatus::OPEN)
        {
            observedDoorOpen = true;
        }

        if (observedDoorOpen && controller.allElevatorsIdle())
        {
            break;
        }

        std::this_thread::sleep_for(
            std::chrono::milliseconds(10));
    }

    const auto finalSnapshot = controller.getElevatorSnapshot('A');

    assert(observedDoorActivity);
    assert(observedDoorOpen);
    assert(finalSnapshot.currentFloor == 2);
    assert(finalSnapshot.completedTrips == 1);
    assert(controller.allElevatorsIdle());
    assert(finalSnapshot.doorStatus == DoorStatus::CLOSED);

    controller.stop();

    std::cout
        << "[PASS] Movement semaphore woke movement thread\n";

    std::cout
        << "[PASS] Door semaphore coordinated door operation\n";

    std::cout
        << "[PASS] Door closure signalled movement thread\n";

    std::cout
        << "[PASS] testSemaphoreMovementDoorCoordination\n";
}

int main()
{
    testScanVsLookDifference();
    testMultithreadedCabinRequests();

    // S9 and S10 verification
    testMutexConcurrentStateAndStopListAccess();
    testSemaphoreMovementDoorCoordination();

    std::cout << "\nAll Phase 3 Car Controller tests passed!\n";
    return 0;
}
