#include <atomic>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "car_controller/CarController.h"
#include "common/Config.h"
#include "common/Types.h"
#include "dispatcher/Dispatcher.h"
#include "energy_maintenance/EnergyMonitor.h"
#include "energy_maintenance/MaintenanceManager.h"
#include "synchronization/SyncPrimitives.h"
#include "threads/ManagedPthread.h"

using namespace elevator;
using namespace elevator::car_controller;
using namespace elevator::dispatcher;
using namespace elevator::energy_maintenance;
using namespace elevator::sync;
using namespace elevator::threads;

static void testSynchronizationPrimitivesAndDeadlockGuard() {
    // 1. Error-checking mutex catches recursive self-lock instead of hanging
    PosixMutex mtx;
    assert(mtx.lock() == 0);
    assert(mtx.lock() == EDEADLK);
    assert(mtx.unlock() == 0);

    // 2. Semaphore timedWait and post wakeup
    PosixSemaphore sem(0);
    assert(!sem.tryWait());
    assert(!sem.timedWait(15));
    assert(sem.post());
    assert(sem.timedWait(100));

    // 3. ReadWriteLock + ThreadBarrier under 8-thread contention
    ReadWriteLock rwLock;
    int sharedCounter = 0;
    constexpr std::size_t kThreads = 8;
    ThreadBarrier barrier(kThreads);

    std::vector<ManagedPthread*> pool;
    for (std::size_t i = 0; i < kThreads; ++i) {
        auto* t = new ManagedPthread("RwWorker-" + std::to_string(i), 256U * 1024U);
        t->start([&, i]() {
            barrier.arriveAndWait();
            for (int iter = 0; iter < 50; ++iter) {
                if (i % 2 == 0) {
                    WriteLockGuard w(rwLock);
                    ++sharedCounter;
                } else {
                    ReadLockGuard r(rwLock);
                    assert(sharedCounter >= 0);
                }
            }
        });
        pool.push_back(t);
    }

    for (auto* t : pool) {
        assert(t->join());
        delete t;
    }
    assert(sharedCounter == 4 * 50);

    std::cout << "[PASS] testSynchronizationPrimitivesAndDeadlockGuard\n";
}

static void testCustomPthreadStackAttributesAcrossModules() {
    const std::array<std::size_t, 3> requested = {
        2048U * 1024U,  // CAR_CONTROLLER
        1024U * 1024U,  // DISPATCHER
        1024U * 1024U   // ENERGY_MAINTENANCE
    };
    const std::array<const char*, 3> names = {
        "CarControllerWorker",
        "DispatcherWorker",
        "EnergyMaintenanceWorker"
    };

    for (std::size_t i = 0; i < 3; ++i) {
        ManagedPthread worker(names[i], requested[i]);
        assert(worker.configuredStackSizeBytes() >= requested[i]);

        std::atomic<bool> stackExercised{false};
        assert(worker.start([&]() {
            // Allocate a 64 KB stack buffer to verify stack usability
            volatile char stackScratch[65536];
            stackScratch[0] = 'A';
            stackScratch[65535] = 'Z';
            assert(stackScratch[0] == 'A' && stackScratch[65535] == 'Z');
            stackExercised.store(true);
        }));
        assert(worker.join());
        assert(stackExercised.load());
        assert(worker.observedActualStackSizeBytes() >= requested[i]);
    }

    std::cout << "[PASS] testCustomPthreadStackAttributesAcrossModules\n";
}

static void testHighContentionMultiModuleStress() {
    CarController controller(5, 3);
    assert(controller.start());

    Dispatcher dispatcher(SchedulingAlgorithm::PRIORITY, 200);
    EnergyMonitor energyMonitor;
    MaintenanceManager maintenance;

    maintenance.configureResourcePool(
        {4, 3, 4},
        {"CarA", "CarB", "CarC"},
        {{2, 1, 2}, {2, 2, 2}, {1, 1, 2}},
        {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}});

    constexpr std::size_t kTotalThreads = 12;
    ThreadBarrier barrier(kTotalThreads);
    std::atomic<bool> stopBackground{false};
    std::atomic<int> totalSubmitted{0};
    std::atomic<int> totalDispatched{0};

    std::vector<ManagedPthread*> threads;

    // 4 Hall-Call Producer Threads (80 concurrent requests)
    for (int p = 0; p < 4; ++p) {
        auto* t = new ManagedPthread("HallProd-" + std::to_string(p), 512U * 1024U);
        t->start([&, p]() {
            barrier.arriveAndWait();
            for (int r = 0; r < 20; ++r) {
                const int floor = 2 + ((r + p * 2) % 8);
                const Direction dir = ((r + p) % 2 == 0) ? Direction::UP : Direction::DOWN;
                if (dispatcher.submitHallRequest(floor, dir, 1 + (r % 5)) == ErrorCode::OK) {
                    totalSubmitted.fetch_add(1);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
        });
        threads.push_back(t);
    }

    // 2 Concurrent Dispatcher Threads
    for (int d = 0; d < 2; ++d) {
        auto* t = new ManagedPthread("DispThread-" + std::to_string(d), 1024U * 1024U);
        t->start([&]() {
            barrier.arriveAndWait();
            while (!stopBackground.load()) {
                dispatcher.updateAllTelemetry(controller.getAllSnapshots());
                const auto batch = dispatcher.dispatchAllAvailable();
                for (const auto& req : batch) {
                    controller.assignHallRequest(
                        req.assignedElevator, req.requestId, req.floor, req.direction);
                    totalDispatched.fetch_add(1);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            }
        });
        threads.push_back(t);
    }

    // 3 Cabin & Capacity Contention Threads
    for (int c = 0; c < 3; ++c) {
        auto* t = new ManagedPthread("CabinStress-" + std::to_string(c), 512U * 1024U);
        t->start([&, c]() {
            barrier.arriveAndWait();
            const std::array<char, 3> cars = {'A', 'B', 'C'};
            for (int k = 0; k < 25; ++k) {
                const char car = cars[(k + c) % 3];
                const ErrorCode boardRc = controller.boardPassengers(car, 3);
                assert(boardRc == ErrorCode::OK ||
                       boardRc == ErrorCode::CAPACITY_EXCEEDED ||
                       boardRc == ErrorCode::ELEVATOR_UNAVAILABLE);

                const auto snap = controller.getAllSnapshots()[static_cast<std::size_t>((k + c) % 3)];
                assert(snap.occupancy >= 0 && snap.occupancy <= snap.maxCapacity);
                assert(snap.currentFloor >= config::kMinFloor &&
                       snap.currentFloor <= config::kMaxFloor);

                controller.submitCabinRequest(car, 1 + ((k + c * 3) % 10));
                if (boardRc == ErrorCode::OK) {
                    controller.alightPassengers(car, 3);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
        });
        threads.push_back(t);
    }

    // 2 Fault & Banker's Resource Contention Threads
    for (int m = 0; m < 2; ++m) {
        auto* t = new ManagedPthread("MaintStress-" + std::to_string(m), 512U * 1024U);
        t->start([&, m]() {
            barrier.arriveAndWait();
            for (int k = 0; k < 15; ++k) {
                const uint64_t fid = maintenance.reportFault(
                    'C', FaultType::MAINTENANCE_WARNING, "Concurrent telemetry check");
                dispatcher.setMaintenanceRestriction('C', maintenance.isElevatorRestricted('C'));
                const auto grant = maintenance.requestMaintenanceResources(
                    static_cast<std::size_t>(m), {1, 0, 1});
                if (grant.granted) {
                    maintenance.releaseMaintenanceResources(
                        static_cast<std::size_t>(m), {1, 0, 1});
                }
                if (fid > 0) {
                    maintenance.resolveFault(fid);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            }
        });
        threads.push_back(t);
    }

    // 1 Continuous Energy Monitor Thread
    auto* energyT = new ManagedPthread("EnergyStress", 1024U * 1024U);
    energyT->start([&]() {
        barrier.arriveAndWait();
        auto prev = controller.getAllSnapshots();
        while (!stopBackground.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
            const auto curr = controller.getAllSnapshots();
            for (std::size_t i = 0; i < config::kElevatorCount; ++i) {
                energyMonitor.syncFromSnapshot(prev[i], curr[i], 8);
            }
            prev = curr;
        }
    });
    threads.push_back(energyT);

    // Join finite producer/cabin/maintenance workers (indices 0..3 and 6..10)
    for (std::size_t i : {0UL, 1UL, 2UL, 3UL, 6UL, 7UL, 8UL, 9UL, 10UL}) {
        assert(threads[i]->join());
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    stopBackground.store(true);
    assert(threads[4]->join());
    assert(threads[5]->join());
    assert(threads[11]->join());

    for (auto* t : threads) {
        delete t;
    }

    assert(totalSubmitted.load() == 80);
    assert(totalDispatched.load() == 80);
    assert(energyMonitor.totalBuildingEstimatedEnergyKwh() > 0.0);

    controller.stop();
    std::cout << "[PASS] testHighContentionMultiModuleStress (80/80 concurrent calls dispatched)\n";
}

static void testRepeatedStartStopLifecycleRace() {
    for (int cycle = 0; cycle < 5; ++cycle) {
        CarController controller(5, 3);
        assert(controller.start());
        controller.assignHallRequest('A', static_cast<uint64_t>(cycle + 1), 6, Direction::UP);
        controller.submitCabinRequest('B', 9);
        if (cycle % 2 == 1) {
            controller.triggerEmergencyRecallAll();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        controller.stop();
        assert(!controller.isRunning());
    }
    std::cout << "[PASS] testRepeatedStartStopLifecycleRace (5/5 clean cycles)\n";
}

int main() {
    testSynchronizationPrimitivesAndDeadlockGuard();
    testCustomPthreadStackAttributesAcrossModules();
    testHighContentionMultiModuleStress();
    testRepeatedStartStopLifecycleRace();
    std::cout << "\nAll Phase 7 Concurrency & Synchronization stress tests passed!\n";
    return 0;
}
