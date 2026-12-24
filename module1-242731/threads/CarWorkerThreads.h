#pragma once
#include "car_controller/Elevator.h"
#include "threads/ManagedPthread.h"
#include "synchronization/SyncPrimitives.h"
#include <atomic>
#include <mutex>
namespace elevator::car_controller {
class CarWorkerThreads {
public:
    explicit CarWorkerThreads(Elevator& e) : elevator_(e) {}
    ~CarWorkerThreads() { stop(); }
    bool start();
    void stop();
    template<typename F> void modify(F action) {
        std::lock_guard<std::mutex> guard(mutex_);
        action(elevator_);
    }
    ElevatorSnapshot snapshot() {
        std::lock_guard<std::mutex> guard(mutex_);
        return elevator_.getSnapshot();
    }
    std::size_t movementStack() const { return movement_.observedActualStackSizeBytes(); }
    std::size_t doorStack() const { return door_.observedActualStackSizeBytes(); }
private:
    void loop(bool doorPhase);
    Elevator& elevator_;
    std::mutex mutex_;
    std::atomic<bool> stopping_{false};
    sync::PosixSemaphore movementReady_{1}, doorReady_{0};
    threads::ManagedPthread movement_{"CarMovement", 1024 * 1024};
    threads::ManagedPthread door_{"CarDoor", 1024 * 1024};
};
}
