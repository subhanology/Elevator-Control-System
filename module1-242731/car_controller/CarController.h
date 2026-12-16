#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <pthread.h>
#include <semaphore.h>

#include "car_controller/Elevator.h"
#include "common/Config.h"
#include "common/ElevatorState.h"
#include "common/Types.h"

namespace elevator::car_controller
{

    class CarController
    {
    public:
        static constexpr std::size_t kCustomThreadStackBytes = 2 * 1024 * 1024; // 2 MB

        explicit CarController(int movementTickMs = 50, int doorTickMs = 30);
        ~CarController();

        CarController(const CarController &) = delete;
        CarController &operator=(const CarController &) = delete;

        bool restoreElevatorStates(
            const std::array<ElevatorSnapshot, config::kElevatorCount> &snapshots);
        bool start();
        void stop();
        bool isRunning() const;

        // Request submission
        ErrorCode submitCabinRequest(char elevatorId, int destinationFloor);
        ErrorCode assignHallRequest(char elevatorId,
                                    uint64_t requestId,
                                    int pickupFloor,
                                    Direction direction);

        // Passenger & operational controls
        ErrorCode boardPassengers(char elevatorId, int count);
        ErrorCode alightPassengers(char elevatorId, int count);
        ErrorCode setElevatorOutOfService(char elevatorId, bool outOfService);
        void setSchedulingAlgorithm(SchedulingAlgorithm algorithm);
        void triggerEmergencyRecallAll();
        void clearEmergencyRecallAll();

        // Thread-safe state snapshots & diagnostics
        ElevatorSnapshot getElevatorSnapshot(char elevatorId) const;
        std::array<ElevatorSnapshot, config::kElevatorCount> getAllSnapshots() const;
        bool allElevatorsIdle() const;

        std::size_t configuredMovementStackSize() const noexcept { return movementStackSize_; }
        std::size_t configuredDoorStackSize() const noexcept { return doorStackSize_; }

        std::size_t actualMovementThreadStackSize() const noexcept
        {
            return actualMovementStackSize_.load();
        }

        std::size_t actualDoorThreadStackSize() const noexcept
        {
            return actualDoorStackSize_.load();
        }

    private:
        static void *movementThreadEntry(void *arg);
        static void *doorThreadEntry(void *arg);

        void runMovementLoop();
        void runDoorLoop();
        int indexForId(char elevatorId) const noexcept;

        int movementTickMs_;
        int doorTickMs_;
        bool running_;
        bool threadsCreated_;

        std::size_t movementStackSize_;
        std::size_t doorStackSize_;

        std::atomic<std::size_t> actualMovementStackSize_{0};
        std::atomic<std::size_t> actualDoorStackSize_{0};

        mutable pthread_mutex_t stateMutex_;
        sem_t movementSem_;
        sem_t doorSem_;

        pthread_t movementThread_;
        pthread_t doorThread_;

        std::array<Elevator, config::kElevatorCount> elevators_;
    };

} // namespace elevator::car_controller
