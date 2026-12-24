#include "car_controller/Elevator.h"
#include "threads/CarWorkerThreads.h"
#include <cassert>
#include <chrono>
#include <thread>
#include <iostream>
using namespace elevator;
using namespace elevator::car_controller;
int main() {
    Elevator faulted('A', 7);
    faulted.setOutOfService(true);
    faulted.triggerEmergencyRecall();
    faulted.tick();
    assert(faulted.currentFloor() == 7);
    faulted.clearEmergencyRecall();
    assert(!faulted.isAvailable());
    faulted.setEmergencyStop(true);
    faulted.setOutOfService(false);
    assert(!faulted.isAvailable());
    faulted.setEmergencyStop(false);
    assert(faulted.isAvailable());
    Elevator suspended('C', 6);
    suspended.triggerEmergencyRecall();
    suspended.setOutOfService(true);
    suspended.tick();
    assert(suspended.currentFloor() == 6);
    suspended.setOutOfService(false);
    for (int i=0; i<15; ++i) suspended.tick();
    assert(suspended.currentFloor() == 1 && suspended.isEmergencyRecallActive());
    assert(suspended.getSnapshot().completedTrips == 0);
    Elevator car('B', 1);
    CarWorkerThreads runtime(car);
    assert(runtime.start());
    runtime.modify([](Elevator& e) {
        e.setSchedulingAlgorithm(SchedulingAlgorithm::SCAN);
        assert(e.addCabinRequest(3) == ErrorCode::OK);
    });
    bool arrived = false, opened = false;
    for (int i = 0; i < 150; ++i) {
        const auto snapshot = runtime.snapshot();
        assert(snapshot.activeAlgorithm == SchedulingAlgorithm::SCAN);
        if (snapshot.currentFloor == 3) arrived = true;
        if (snapshot.currentFloor == 3 && snapshot.doorStatus == DoorStatus::OPEN) opened = true;
        if (arrived && opened) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    assert(arrived && opened);
    assert(runtime.movementStack() == 1024 * 1024);
    assert(runtime.doorStack() == 1024 * 1024);
    runtime.stop();
    std::cout << "PASS: live movement and door threads, stacks, algorithm, fault and stop states\n";
}
