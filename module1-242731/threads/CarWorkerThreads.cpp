#include "threads/CarWorkerThreads.h"
#include <chrono>
#include <thread>
namespace elevator::car_controller {
bool CarWorkerThreads::start() {
    if (!movement_.start([this]{ loop(false); })) return false;
    if (!door_.start([this]{ loop(true); })) { stop(); return false; }
    return true;
}
void CarWorkerThreads::stop() {
    stopping_.store(true);
    movementReady_.post();
    doorReady_.post();
    movement_.join();
    door_.join();
}
void CarWorkerThreads::loop(bool doorPhase) {
    auto& own = doorPhase ? doorReady_ : movementReady_;
    while (!stopping_.load()) {
        if (!own.timedWait(100)) continue;
        if (stopping_.load()) break;
        // A single phase token prevents both threads from advancing one tick.
        const auto delay = doorPhase ? config::kDoorOperationTickMs : config::kFloorTravelTickMs;
        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
        if (stopping_.load()) break;
        std::lock_guard<std::mutex> guard(mutex_);
        if ((elevator_.doorStatus() != DoorStatus::CLOSED) == doorPhase)
            elevator_.tick();
        if (elevator_.doorStatus() == DoorStatus::CLOSED) movementReady_.post();
        else doorReady_.post();
    }
}
}
