#include "car_controller/CarController.h"

#include <chrono>
#include <ctime>
#include <stdexcept>
#include <thread>

namespace elevator::car_controller
{

    namespace
    {

        void addMillisecondsToRealtime(struct timespec &ts, int ms)
        {
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += ms / 1000;
            ts.tv_nsec += static_cast<long>(ms % 1000) * 1000000L;
            if (ts.tv_nsec >= 1000000000L)
            {
                ts.tv_sec += 1;
                ts.tv_nsec -= 1000000000L;
            }
        }

        std::size_t getCurrentThreadStackSize()
        {
            pthread_attr_t attr;

            if (pthread_getattr_np(pthread_self(), &attr) != 0)
            {
                return 0;
            }

            std::size_t stackSize = 0;

            const int result = pthread_attr_getstacksize(&attr, &stackSize);

            pthread_attr_destroy(&attr);

            return (result == 0) ? stackSize : 0;
        }

    } // namespace

    CarController::CarController(int movementTickMs, int doorTickMs)
        : movementTickMs_(movementTickMs > 0 ? movementTickMs : 50),
          doorTickMs_(doorTickMs > 0 ? doorTickMs : 30),
          running_(false),
          threadsCreated_(false),
          movementStackSize_(0),
          doorStackSize_(0),
          elevators_{
              Elevator(config::kElevatorIds[0], config::kMinFloor),
              Elevator(config::kElevatorIds[1], config::kMinFloor),
              Elevator(config::kElevatorIds[2], config::kMinFloor)}
    {
        if (pthread_mutex_init(&stateMutex_, nullptr) != 0)
        {
            throw std::runtime_error("Failed to initialize CarController mutex");
        }
        if (sem_init(&movementSem_, 0, 0) != 0)
        {
            pthread_mutex_destroy(&stateMutex_);
            throw std::runtime_error("Failed to initialize CarController movement semaphore");
        }
        if (sem_init(&doorSem_, 0, 0) != 0)
        {
            sem_destroy(&movementSem_);
            pthread_mutex_destroy(&stateMutex_);
            throw std::runtime_error("Failed to initialize CarController door semaphore");
        }
    }

    bool CarController::restoreElevatorStates(
        const std::array<ElevatorSnapshot, config::kElevatorCount> &snapshots)
    {

        pthread_mutex_lock(&stateMutex_);

        if (running_)
        {
            pthread_mutex_unlock(&stateMutex_);
            return false;
        }

        for (const auto &snapshot : snapshots)
        {
            const int idx = indexForId(snapshot.elevatorId);

            if (idx >= 0)
            {
                elevators_[idx].restoreFromSnapshot(snapshot);
            }
        }

        pthread_mutex_unlock(&stateMutex_);
        return true;
    }

    CarController::~CarController()
    {
        stop();
        sem_destroy(&doorSem_);
        sem_destroy(&movementSem_);
        pthread_mutex_destroy(&stateMutex_);
    }

    bool CarController::start()
    {
        pthread_mutex_lock(&stateMutex_);
        if (running_)
        {
            pthread_mutex_unlock(&stateMutex_);
            return true;
        }
        running_ = true;
        pthread_mutex_unlock(&stateMutex_);

        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, kCustomThreadStackBytes);
        pthread_attr_getstacksize(&attr, &movementStackSize_);
        doorStackSize_ = movementStackSize_;

        const int rcMove = pthread_create(&movementThread_, &attr, &CarController::movementThreadEntry, this);
        const int rcDoor = pthread_create(&doorThread_, &attr, &CarController::doorThreadEntry, this);
        pthread_attr_destroy(&attr);

        if (rcMove != 0 || rcDoor != 0)
        {
            pthread_mutex_lock(&stateMutex_);
            running_ = false;
            pthread_mutex_unlock(&stateMutex_);
            sem_post(&movementSem_);
            sem_post(&doorSem_);
            if (rcMove == 0)
            {
                pthread_join(movementThread_, nullptr);
            }
            if (rcDoor == 0)
            {
                pthread_join(doorThread_, nullptr);
            }
            return false;
        }

        threadsCreated_ = true;
        return true;
    }

    void CarController::stop()
    {
        pthread_mutex_lock(&stateMutex_);
        if (!running_ && !threadsCreated_)
        {
            pthread_mutex_unlock(&stateMutex_);
            return;
        }
        running_ = false;
        pthread_mutex_unlock(&stateMutex_);

        sem_post(&movementSem_);
        sem_post(&doorSem_);

        if (threadsCreated_)
        {
            pthread_join(movementThread_, nullptr);
            pthread_join(doorThread_, nullptr);
            threadsCreated_ = false;
        }
    }

    bool CarController::isRunning() const
    {
        pthread_mutex_lock(&stateMutex_);
        const bool active = running_;
        pthread_mutex_unlock(&stateMutex_);
        return active;
    }

    int CarController::indexForId(char elevatorId) const noexcept
    {
        for (std::size_t i = 0; i < config::kElevatorIds.size(); ++i)
        {
            if (config::kElevatorIds[i] == elevatorId)
            {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    ErrorCode CarController::submitCabinRequest(char elevatorId, int destinationFloor)
    {
        const int idx = indexForId(elevatorId);
        if (idx < 0)
        {
            return ErrorCode::INVALID_ELEVATOR;
        }

        pthread_mutex_lock(&stateMutex_);
        const ErrorCode rc = elevators_[idx].addCabinRequest(destinationFloor);
        const bool needDoor = (elevators_[idx].doorStatus() != DoorStatus::CLOSED);
        pthread_mutex_unlock(&stateMutex_);

        if (rc == ErrorCode::OK)
        {
            if (needDoor)
            {
                sem_post(&doorSem_);
            }
            else
            {
                sem_post(&movementSem_);
            }
        }
        return rc;
    }

    ErrorCode CarController::assignHallRequest(char elevatorId,
                                               uint64_t requestId,
                                               int pickupFloor,
                                               Direction direction)
    {
        const int idx = indexForId(elevatorId);
        if (idx < 0)
        {
            return ErrorCode::INVALID_ELEVATOR;
        }

        pthread_mutex_lock(&stateMutex_);
        const ErrorCode rc = elevators_[idx].assignHallPickup(requestId, pickupFloor, direction);
        const bool needDoor = (elevators_[idx].doorStatus() != DoorStatus::CLOSED);
        pthread_mutex_unlock(&stateMutex_);

        if (rc == ErrorCode::OK)
        {
            if (needDoor)
            {
                sem_post(&doorSem_);
            }
            else
            {
                sem_post(&movementSem_);
            }
        }
        return rc;
    }

    ErrorCode CarController::boardPassengers(char elevatorId, int count)
    {
        const int idx = indexForId(elevatorId);
        if (idx < 0)
        {
            return ErrorCode::INVALID_ELEVATOR;
        }
        pthread_mutex_lock(&stateMutex_);
        const ErrorCode rc = elevators_[idx].boardPassengers(count);
        pthread_mutex_unlock(&stateMutex_);
        return rc;
    }

    ErrorCode CarController::alightPassengers(char elevatorId, int count)
    {
        const int idx = indexForId(elevatorId);
        if (idx < 0)
        {
            return ErrorCode::INVALID_ELEVATOR;
        }
        pthread_mutex_lock(&stateMutex_);
        const ErrorCode rc = elevators_[idx].alightPassengers(count);
        pthread_mutex_unlock(&stateMutex_);
        return rc;
    }

    ErrorCode CarController::setElevatorOutOfService(char elevatorId, bool outOfService)
    {
        const int idx = indexForId(elevatorId);
        if (idx < 0)
        {
            return ErrorCode::INVALID_ELEVATOR;
        }
        pthread_mutex_lock(&stateMutex_);
        elevators_[idx].setOutOfService(outOfService);
        pthread_mutex_unlock(&stateMutex_);
        sem_post(&movementSem_);
        return ErrorCode::OK;
    }

    void CarController::setSchedulingAlgorithm(SchedulingAlgorithm algorithm)
    {
        pthread_mutex_lock(&stateMutex_);
        for (auto &car : elevators_)
        {
            car.setSchedulingAlgorithm(algorithm);
        }
        pthread_mutex_unlock(&stateMutex_);
    }

    void CarController::triggerEmergencyRecallAll()
    {
        pthread_mutex_lock(&stateMutex_);
        for (auto &car : elevators_)
        {
            car.triggerEmergencyRecall();
        }
        pthread_mutex_unlock(&stateMutex_);
        sem_post(&doorSem_);
        sem_post(&movementSem_);
    }

    void CarController::clearEmergencyRecallAll()
    {
        pthread_mutex_lock(&stateMutex_);
        for (auto &car : elevators_)
        {
            car.clearEmergencyRecall();
        }
        pthread_mutex_unlock(&stateMutex_);
        sem_post(&movementSem_);
    }

    ElevatorSnapshot CarController::getElevatorSnapshot(char elevatorId) const
    {
        const int idx = indexForId(elevatorId);
        if (idx < 0)
        {
            return ElevatorSnapshot{};
        }
        pthread_mutex_lock(&stateMutex_);
        const ElevatorSnapshot snap = elevators_[idx].getSnapshot();
        pthread_mutex_unlock(&stateMutex_);
        return snap;
    }

    std::array<ElevatorSnapshot, config::kElevatorCount> CarController::getAllSnapshots() const
    {
        std::array<ElevatorSnapshot, config::kElevatorCount> snaps{};
        pthread_mutex_lock(&stateMutex_);
        for (std::size_t i = 0; i < config::kElevatorCount; ++i)
        {
            snaps[i] = elevators_[i].getSnapshot();
        }
        pthread_mutex_unlock(&stateMutex_);
        return snaps;
    }

    bool CarController::allElevatorsIdle() const
    {
        pthread_mutex_lock(&stateMutex_);
        bool idle = true;
        for (const auto &car : elevators_)
        {
            if (car.hasPendingStops() ||
                car.doorStatus() != DoorStatus::CLOSED ||
                (car.state() != ElevatorOperationalState::IDLE &&
                 car.state() != ElevatorOperationalState::OUT_OF_SERVICE))
            {
                idle = false;
                break;
            }
        }
        pthread_mutex_unlock(&stateMutex_);
        return idle;
    }

    void *CarController::movementThreadEntry(void *arg)
    {
        auto *self = static_cast<CarController *>(arg);

        self->actualMovementStackSize_.store(
            getCurrentThreadStackSize());

        self->runMovementLoop();
        return nullptr;
    }

    void *CarController::doorThreadEntry(void *arg)
    {
        auto *self = static_cast<CarController *>(arg);

        self->actualDoorStackSize_.store(
            getCurrentThreadStackSize());

        self->runDoorLoop();
        return nullptr;
    }

    void CarController::runMovementLoop()
    {
        while (true)
        {
            struct timespec ts{};
            addMillisecondsToRealtime(ts, movementTickMs_);
            sem_timedwait(&movementSem_, &ts);

            pthread_mutex_lock(&stateMutex_);
            if (!running_)
            {
                pthread_mutex_unlock(&stateMutex_);
                break;
            }

            bool signalDoors = false;
            for (auto &car : elevators_)
            {
                if (car.doorStatus() == DoorStatus::CLOSED)
                {
                    car.tick();
                    if (car.doorStatus() != DoorStatus::CLOSED)
                    {
                        signalDoors = true;
                    }
                }
            }
            pthread_mutex_unlock(&stateMutex_);

            if (signalDoors)
            {
                sem_post(&doorSem_);
            }
        }
    }

    void CarController::runDoorLoop()
    {
        while (true)
        {
            struct timespec ts{};
            addMillisecondsToRealtime(ts, doorTickMs_);
            sem_timedwait(&doorSem_, &ts);

            pthread_mutex_lock(&stateMutex_);
            if (!running_)
            {
                pthread_mutex_unlock(&stateMutex_);
                break;
            }

            bool signalMovement = false;
            for (auto &car : elevators_)
            {
                if (car.doorStatus() != DoorStatus::CLOSED)
                {
                    car.tick();
                    if (car.doorStatus() == DoorStatus::CLOSED)
                    {
                        signalMovement = true;
                    }
                }
            }
            pthread_mutex_unlock(&stateMutex_);

            if (signalMovement)
            {
                sem_post(&movementSem_);
            }
        }
    }

} // namespace elevator::car_controller
