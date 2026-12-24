#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>

#include "car_controller/CarController.h"
#include "common/Config.h"
#include "common/IPCProtocol.h"
#include "common/Types.h"
#include "ipc/NamedFifo.h"
#include "ipc/PipeChannel.h"
#include "signals/CarSignals.h"
#include "processes/CarRuntime.h"
#include "threads/CarWorkerThreads.h"
#include "synchronization/SyncPrimitives.h"
#include "threads/ManagedPthread.h"

#include <array>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <sys/types.h>
#include <sys/wait.h>
#include <vector>
#include <poll.h>
#include <algorithm>

#include <condition_variable>
#include <deque>
#include <mutex>

#include "car_controller/Elevator.h"


namespace elevator::car_controller {
using namespace elevator::ipc;
    pid_t gCarWorkerProcessGroup = -1;

    struct CarWorker
    {
        char id = '\0';
        pid_t pid = -1;
        PipeChannel commandPipe;
        PipeChannel statusPipe;
        bool ready = false;
        bool running = false;
        ElevatorSnapshot previous{};
        uint64_t unsentFloors = 0, unsentTrips = 0, unsentMs = 0;
        std::chrono::steady_clock::time_point lastTelemetry{};
    };

    enum class WorkerWaitResult
    {
        RUNNING,
        REAPED,
        ERROR
    };

    // Check whether a particular worker has exited without blocking.
    WorkerWaitResult reapWorkerNonBlocking(CarWorker &worker, int *exitStatus = nullptr)
    {
        if (worker.pid <= 0)
            return WorkerWaitResult::REAPED;

        int status = 0;
        pid_t result;

        do
        {
            result = ::waitpid(worker.pid, &status, WNOHANG);
        } while (result < 0 && errno == EINTR);

        if (result == 0)
            return WorkerWaitResult::RUNNING;

        if (result == worker.pid || (result < 0 && errno == ECHILD))
        {
            if (exitStatus && result == worker.pid)
                *exitStatus = status;

            worker.pid = -1;
            worker.running = false;
            worker.ready = false;
            return WorkerWaitResult::REAPED;
        }

        return WorkerWaitResult::ERROR;
    }

    // Reap all workers, allowing graceful exit before escalating.
    bool shutdownWorkers(
        std::array<CarWorker, config::kElevatorCount> &workers,
        unsigned int gracefulTimeoutMs = 1500,
        unsigned int terminateTimeoutMs = 500)
    {
        // 1. Request graceful shutdown.
        for (auto &worker : workers)
        {
            if (worker.pid <= 0)
                continue;

            auto command = makeEnvelope(
                MessageType::SHUTDOWN_COMMAND,
                ModuleId::CAR_CONTROLLER,
                ModuleId::CAR_CONTROLLER);

            worker.commandPipe.send(command);
        }

        // 2. Wait for graceful shutdown.
        auto waitUntil = [&](unsigned int timeoutMs)
        {
            const auto deadline =
                std::chrono::steady_clock::now() +
                std::chrono::milliseconds(timeoutMs);

            while (std::chrono::steady_clock::now() < deadline)
            {
                bool allFinished = true;

                for (auto &worker : workers)
                {
                    if (worker.pid <= 0)
                        continue;

                    const auto result = reapWorkerNonBlocking(worker);

                    if (result == WorkerWaitResult::RUNNING)
                        allFinished = false;

                    if (result == WorkerWaitResult::ERROR)
                        allFinished = false;
                }

                if (allFinished)
                    return true;

                std::this_thread::sleep_for(
                    std::chrono::milliseconds(10));
            }

            return false;
        };

        waitUntil(gracefulTimeoutMs);

        // 3. SIGTERM remaining workers.
        for (auto &worker : workers)
        {
            if (worker.pid > 0)
                ::kill(worker.pid, SIGTERM);
        }

        waitUntil(terminateTimeoutMs);

        // 4. SIGKILL any remaining workers.
        for (auto &worker : workers)
        {
            if (worker.pid > 0)
                ::kill(worker.pid, SIGKILL);
        }

        // 5. Final blocking waitpid() to reap remaining children.
        bool allReaped = true;

        for (auto &worker : workers)
        {
            if (worker.pid <= 0)
                continue;

            int status = 0;
            pid_t result;

            do
            {
                result = ::waitpid(worker.pid, &status, 0);
            } while (result < 0 && errno == EINTR);

            if (result == worker.pid ||
                (result < 0 && errno == ECHILD))
            {
                worker.pid = -1;
                worker.running = false;
                worker.ready = false;
            }
            else
            {
                allReaped = false;
            }
        }

        return allReaped;
    }

    bool spawnCarWorker(CarWorker &worker, const std::string &ipcDir, pid_t &workerPgid)
    {
        int commandFds[2] = {-1, -1};
        int statusFds[2] = {-1, -1};

        if (::pipe(commandFds) != 0)
        {
            return false;
        }

        if (::pipe(statusFds) != 0)
        {
            ::close(commandFds[0]);
            ::close(commandFds[1]);
            return false;
        }

        const pid_t pid = ::fork();

        if (pid < 0)
        {
            ::close(commandFds[0]);
            ::close(commandFds[1]);
            ::close(statusFds[0]);
            ::close(statusFds[1]);
            return false;
        }

        if (pid == 0)
        {
            // Place every car worker in one dedicated process group. The first
            // worker becomes the group leader; later workers join that PGID.
            const pid_t targetPgid = (workerPgid > 0) ? workerPgid : 0;
            if (::setpgid(0, targetPgid) != 0) ::_exit(126);

            // Child: keep only its command-read and status-write descriptors.
            const int readFd = commandFds[0];
            const int writeFd = statusFds[1];

            ::close(commandFds[1]);
            ::close(statusFds[0]);

            const long maxFd = ::sysconf(_SC_OPEN_MAX);
            for (int fd = 3; fd < maxFd; ++fd)
            {
                if (fd != readFd && fd != writeFd)
                {
                    ::close(fd);
                }
            }

            const std::string readArg = std::to_string(readFd);
            const std::string writeArg = std::to_string(writeFd);
            const std::string idArg(1, worker.id);

            ::execl("/proc/self/exe",
                    "elevator_module_proc",
                    "--module", "car_worker",
                    "--pipe-read", readArg.c_str(),
                    "--pipe-write", writeArg.c_str(),
                    "--ipc-dir", ipcDir.c_str(),
                    "--elevator-id", idArg.c_str(),
                    static_cast<char *>(nullptr));

            ::_exit(127);
        }

        // Parent also calls setpgid to close the fork/exec race.
        const pid_t targetPgid = (workerPgid > 0) ? workerPgid : pid;
        if (::setpgid(pid, targetPgid) != 0 && errno != EACCES && errno != ESRCH) {
            ::kill(pid, SIGTERM);
            ::waitpid(pid, nullptr, 0);
            ::close(commandFds[0]); ::close(commandFds[1]);
            ::close(statusFds[0]); ::close(statusFds[1]);
            return false;
        }
        if (workerPgid <= 0) workerPgid = pid;

        // Parent: keep command-write and status-read descriptors.
        ::close(commandFds[0]);
        ::close(statusFds[1]);

        worker.pid = pid;
        worker.commandPipe = PipeChannel::adoptEnds(-1, commandFds[1]);
        worker.statusPipe = PipeChannel::adoptEnds(statusFds[0], -1);
        worker.running = true;

        return true;
    }

    int runCarWorkerProcess(PipeChannel &channel, char elevatorId)
    {
        if (!CarSignals::install()) return 1;
        Elevator elevator(elevatorId);
        CarWorkerThreads threads(elevator);
        if (!threads.start()) return 2;

        uint64_t sequence = 1;
        auto ready = makeEnvelope(
            MessageType::PROCESS_READY,
            ModuleId::CAR_CONTROLLER,
            ModuleId::CAR_CONTROLLER,
            sequence++);

        ready.payload.processReady.pid = ::getpid();
        ready.payload.processReady.ppid = ::getppid();
        ready.payload.processReady.module = ModuleId::CAR_CONTROLLER;

        if (!channel.send(ready))
        {
            return 2;
        }

        while (!CarSignals::isShutdownRequested())
        {
            if (CarSignals::consumeRealtimeRecall()) {
                // Signal handler only sets a sig_atomic_t flag; mutate elevator
                // state here in the normal worker loop, never in signal context.
                threads.modify([](Elevator& elevator){ elevator.triggerEmergencyRecall(); });
            }

            if (CarSignals::consumeUsr1()) threads.modify([](Elevator& e){ e.setEmergencyStop(true); });
            IPCEnvelope command{};

            const auto result = channel.receive(command, 20);

            if (result == ChannelPollStatus::CLOSED_OR_EOF)
            {
                break;
            }

            if (result == ChannelPollStatus::MESSAGE_READY)
            {
                if (command.header.type == MessageType::SHUTDOWN_COMMAND) break;
                ErrorCode outcome = ErrorCode::OK;
                bool reportOutcome = false;
                threads.modify([&](Elevator& elevator) {
                switch (command.header.type)
                {
                case MessageType::HALL_REQUEST_ASSIGN:
                    if (command.payload.hallAssign.elevatorId == elevatorId)
                    {
                        reportOutcome = true;
                        outcome = elevator.assignHallPickup(
                            command.payload.hallAssign.requestId,
                            command.payload.hallAssign.pickupFloor,
                            command.payload.hallAssign.requestedDirection);
                    }
                    break;

                case MessageType::CABIN_DESTINATION:
                    if (command.payload.carControl.elevatorId == elevatorId)
                    {
                        reportOutcome = true;
                        outcome = elevator.addCabinRequest(command.payload.carControl.floor);
                    }
                    break;

                case MessageType::BOARD_PASSENGER:
                    if (command.payload.carControl.elevatorId == elevatorId)
                    {
                        reportOutcome = true;
                        outcome = elevator.boardPassengers(command.payload.carControl.passengerCount);
                    }
                    break;

                case MessageType::ALIGHT_PASSENGER:
                    if (command.payload.carControl.elevatorId == elevatorId)
                    {
                        reportOutcome = true;
                        outcome = elevator.alightPassengers(command.payload.carControl.passengerCount);
                    }
                    break;

                case MessageType::EMERGENCY_RECALL:
                    if (command.payload.emergencyRecall.activate)
                    {
                        elevator.triggerEmergencyRecall();
                    }
                    else
                    {
                        elevator.clearEmergencyRecall();
                    }
                    break;

                case MessageType::FAULT_ALERT:
                    if (command.payload.faultAlert.elevatorId == elevatorId)
                    {
                        elevator.setOutOfService(
                            command.payload.faultAlert.restrictAssignments != 0);
                    }
                    break;

                case MessageType::SET_CAR_ALGORITHM:
                    if (command.payload.setDispatchAlgorithm.algorithm <= static_cast<uint8_t>(SchedulingAlgorithm::LOOK))
                        elevator.setSchedulingAlgorithm(static_cast<SchedulingAlgorithm>(command.payload.setDispatchAlgorithm.algorithm));
                    break;
                case MessageType::CAR_EMERGENCY_STOP:
                    elevator.setEmergencyStop(command.payload.emergencyRecall.activate != 0);
                    break;

                default:
                    break;
                }
                });
                if (reportOutcome) {
                    auto response = makeEnvelope(MessageType::CAR_COMMAND_RESULT,
                        ModuleId::CAR_CONTROLLER, ModuleId::CAR_CONTROLLER, sequence++);
                    response.header.timestampMs = command.header.timestampMs;
                    response.payload.carCommandResult.elevatorId = elevatorId;
                    response.payload.carCommandResult.command = command.header.type;
                    response.payload.carCommandResult.result = outcome;
                    if (command.header.type == MessageType::HALL_REQUEST_ASSIGN)
                        response.payload.carCommandResult.requestId = command.payload.hallAssign.requestId;
                    channel.send(response);
                }
            }

            const auto snapshot = threads.snapshot();

            auto telemetry = makeEnvelope(
                MessageType::ELEVATOR_TELEMETRY,
                ModuleId::CAR_CONTROLLER,
                ModuleId::CAR_CONTROLLER,
                sequence++);

            telemetry.payload.telemetry.elevatorId = snapshot.elevatorId;
            telemetry.payload.telemetry.currentFloor = snapshot.currentFloor;
            telemetry.payload.telemetry.currentDirection = snapshot.currentDirection;
            telemetry.payload.telemetry.state = snapshot.state;
            telemetry.payload.telemetry.doorStatus = snapshot.doorStatus;
            telemetry.payload.telemetry.occupancy = snapshot.occupancy;
            telemetry.payload.telemetry.maxCapacity = snapshot.maxCapacity;
            telemetry.payload.telemetry.available = snapshot.available ? 1 : 0;
            telemetry.payload.telemetry.totalDistanceTravelled =
                snapshot.totalDistanceTravelled;
            telemetry.payload.telemetry.completedTrips =
                snapshot.completedTrips;

            uint16_t stopMask = 0;

            for (int floor = config::kMinFloor;
                 floor <= config::kMaxFloor;
                 ++floor)
            {
                if (snapshot.pendingStops[static_cast<std::size_t>(floor)])
                {
                    stopMask |= static_cast<uint16_t>(1U << floor);
                }
            }

            telemetry.payload.telemetry.pendingStopsMask = stopMask;

            telemetry.payload.telemetry.nextTargetFloor =
                snapshot.nextTargetFloor;

            telemetry.payload.telemetry.emergencyRecallActive =
                snapshot.emergencyRecallActive ? 1 : 0;
            telemetry.payload.telemetry.activeCarAlgorithm = static_cast<uint8_t>(snapshot.activeAlgorithm);
            telemetry.payload.telemetry.workerPid = ::getpid();
            telemetry.payload.telemetry.movementStack = threads.movementStack();
            telemetry.payload.telemetry.doorStack = threads.doorStack();

            channel.send(telemetry); // periodic snapshot can be retried on next iteration

            std::this_thread::sleep_for(std::chrono::milliseconds(
                100));
        }

        return 0;
    }

    int runCarControllerProcess(PipeChannel &pipeChan, const std::string &ipcDir)
    {
        if (!CarSignals::install()) return 1;
        NamedFifo dispToCar(ipcDir + "/disp_to_car.fifo");
        NamedFifo energyToCar(ipcDir + "/energy_to_car.fifo");
        NamedFifo carToDisp(ipcDir + "/car_to_disp.fifo");
        NamedFifo carToEnergy(ipcDir + "/car_to_energy.fifo");

        if (!dispToCar.openForRead() ||
            !energyToCar.openForRead() ||
            !carToDisp.openForWrite(3000) ||
            !carToEnergy.openForWrite(3000))
        {
            return 2;
        }

        std::array<CarWorker, config::kElevatorCount> workers{};
        pid_t workerPgid = -1;

        for (std::size_t i = 0; i < workers.size(); ++i)
        {
            workers[i].id = config::kElevatorIds[i];
            workers[i].previous.elevatorId = workers[i].id;

            if (!spawnCarWorker(workers[i], ipcDir, workerPgid))
            {
                shutdownWorkers(workers);
                return 3;
            }
        }

        gCarWorkerProcessGroup = workerPgid;

        // Wait until all three independent car workers report ready.
        std::size_t readyCount = 0;
        const auto startupDeadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);

        while (readyCount < workers.size() &&
               std::chrono::steady_clock::now() < startupDeadline)
        {
            for (auto &worker : workers)
            {
                if (worker.ready)
                {
                    continue;
                }

                IPCEnvelope message{};
                const auto result = worker.statusPipe.receive(message, 10);

                if (result == ChannelPollStatus::MESSAGE_READY &&
                    message.header.type == MessageType::PROCESS_READY &&
                    message.payload.processReady.pid == worker.pid &&
                    message.payload.processReady.ppid == ::getpid())
                {
                    worker.ready = true;
                    ++readyCount;
                }
            }
        }

        if (readyCount != workers.size())
        {
            shutdownWorkers(workers);
            return 4;
        }

        auto ready = makeEnvelope(
            MessageType::PROCESS_READY,
            ModuleId::CAR_CONTROLLER,
            ModuleId::SUPERVISOR);

        ready.payload.processReady.pid = ::getpid();
        ready.payload.processReady.ppid = ::getppid();
        ready.payload.processReady.module = ModuleId::CAR_CONTROLLER;

        if (!pipeChan.send(ready))
        {
            if (!pipeChan.send(ready))
            {
                shutdownWorkers(workers);
                return 5;
            }
        }

        // Report each successfully exec'd worker to the Supervisor. The
        // STATUS_REPORT fields are used here as: pid=worker PID,
        // metricA=elevator ID (ASCII), metricB=worker PPID, healthy=ready.
        uint64_t registrationSequence = 1;
        for (const auto &worker : workers)
        {
            auto registration = makeEnvelope(
                MessageType::STATUS_REPORT,
                ModuleId::CAR_CONTROLLER,
                ModuleId::SUPERVISOR,
                registrationSequence++);
            registration.payload.statusReport.pid = worker.pid;
            registration.payload.statusReport.metricA =
                static_cast<uint64_t>(static_cast<unsigned char>(worker.id));
            registration.payload.statusReport.metricB =
                static_cast<uint64_t>(::getpid());
            registration.payload.statusReport.healthy = worker.ready ? 1 : 0;

            if (!pipeChan.send(registration))
            {
                const bool workersReaped = shutdownWorkers(workers);

                if (!workersReaped)
                {
                    std::cerr
                        << "ERROR: Failed to reap all workers after registration failure.\n";
                }

                return 6;
            }
        }

        uint64_t sequence = 1;

        bool recalling = false;
        uint64_t totalDistance = 0;

        auto sendToWorker = [&](char elevatorId, const IPCEnvelope &message)
        {
            for (auto &worker : workers)
            {
                if (worker.id == elevatorId && worker.running && worker.commandPipe.send(message))
                    return true;
            }
            auto failure = makeEnvelope(MessageType::CAR_COMMAND_RESULT,
                ModuleId::CAR_CONTROLLER, ModuleId::SUPERVISOR, sequence++);
            failure.header.timestampMs = message.header.timestampMs;
            failure.payload.carCommandResult.elevatorId = elevatorId;
            failure.payload.carCommandResult.command = message.header.type;
            failure.payload.carCommandResult.result = ErrorCode::IPC_ERROR;
            if (message.header.type == MessageType::HALL_REQUEST_ASSIGN) {
                failure.payload.carCommandResult.requestId = message.payload.hallAssign.requestId;
                pipeChan.send(failure);
                failure.header.receiver = ModuleId::DISPATCHER;
                carToDisp.send(failure);
            } else {
                pipeChan.send(failure);
            }
            return false;
        };

        auto broadcastToWorkers = [&](const IPCEnvelope &message)
        {
            for (auto &worker : workers)
            {
                if (worker.running)
                {
                    worker.commandPipe.send(message);
                }
            }
        };

        while (!CarSignals::isShutdownRequested())
        {

            for (auto &worker : workers)
            {
                if (worker.pid <= 0) continue;
                const auto result = reapWorkerNonBlocking(worker);
                if (result != WorkerWaitResult::REAPED) continue;
                worker.commandPipe.closeAll();
                worker.statusPipe.closeAll();
                auto failure = makeEnvelope(MessageType::ELEVATOR_TELEMETRY,
                    ModuleId::CAR_CONTROLLER, ModuleId::DISPATCHER, sequence++);
                auto &t = failure.payload.telemetry;
                t.elevatorId = worker.id;
                t.currentFloor = worker.previous.currentFloor;
                t.state = ElevatorOperationalState::OUT_OF_SERVICE;
                t.available = 0;
                t.doorStatus = worker.previous.doorStatus;
                t.occupancy = worker.previous.occupancy;
                t.maxCapacity = worker.previous.maxCapacity;
                t.totalDistanceTravelled = worker.previous.totalDistanceTravelled;
                t.completedTrips = worker.previous.completedTrips;
                t.emergencyRecallActive = recalling;
                t.activeCarAlgorithm = static_cast<uint8_t>(worker.previous.activeAlgorithm);
                carToDisp.send(failure);
                failure.header.receiver = ModuleId::SUPERVISOR;
                pipeChan.send(failure);
                auto event = makeEnvelope(MessageType::ENERGY_EVENT,
                    ModuleId::CAR_CONTROLLER, ModuleId::ENERGY_MAINTENANCE, sequence++);
                event.payload.energyEvent.elevatorId = worker.id;
                event.payload.energyEvent.currentFloor = t.currentFloor;
                event.payload.energyEvent.activityState = t.state;
                event.payload.energyEvent.emergencyRecallActive = recalling;
                // Zero duration distinguishes worker exit from normal samples.
                event.payload.energyEvent.durationMs = 0;
                carToEnergy.send(event);
                std::cerr << "Car worker " << worker.id << " exited; healthy cars continue\n";
            }

            if (CarSignals::consumeUsr1())
            {
                auto stop = makeEnvelope(MessageType::CAR_EMERGENCY_STOP,
                    ModuleId::CAR_CONTROLLER, ModuleId::CAR_CONTROLLER, sequence++);
                stop.payload.emergencyRecall.activate = 1;
                broadcastToWorkers(stop);
            }

            // Commands from the Supervisor.
            IPCEnvelope supervisorCommand{};
            const auto supervisorResult = pipeChan.receive(supervisorCommand, 5);

            if (supervisorResult == ChannelPollStatus::CLOSED_OR_EOF)
            {
                break;
            }

            if (supervisorResult == ChannelPollStatus::MESSAGE_READY)
            {
                if (supervisorCommand.header.type == MessageType::SHUTDOWN_COMMAND)
                {
                    break;
                }

                if (supervisorCommand.header.type == MessageType::EMERGENCY_RECALL)
                {
                    recalling = supervisorCommand.payload.emergencyRecall.activate != 0;
                    if (recalling) {
                        if (gCarWorkerProcessGroup <= 0 ||
                            ::killpg(gCarWorkerProcessGroup, CarSignals::recallSignal()) != 0) {
                            std::cerr << "Car Controller: killpg emergency recall failed: "
                                      << std::strerror(errno) << "\n";
                            broadcastToWorkers(supervisorCommand); // safe fallback
                        }
                    } else {
                        broadcastToWorkers(supervisorCommand); // clear is not a signal
                    }
                }
                else if (supervisorCommand.header.type == MessageType::SET_CAR_ALGORITHM ||
                         supervisorCommand.header.type == MessageType::CAR_EMERGENCY_STOP)
                {
                    broadcastToWorkers(supervisorCommand);
                }
                else if (supervisorCommand.header.type == MessageType::CABIN_DESTINATION ||
                         supervisorCommand.header.type == MessageType::BOARD_PASSENGER ||
                         supervisorCommand.header.type == MessageType::ALIGHT_PASSENGER)
                {
                    sendToWorker(supervisorCommand.payload.carControl.elevatorId,
                                 supervisorCommand);
                }

                if (supervisorCommand.header.type == MessageType::HEARTBEAT)
                {
                    auto report = makeEnvelope(
                        MessageType::STATUS_REPORT,
                        ModuleId::CAR_CONTROLLER,
                        ModuleId::SUPERVISOR,
                        sequence++);

                    report.payload.statusReport.pid = ::getpid();
                    report.payload.statusReport.metricA = std::count_if(workers.begin(), workers.end(),
                        [](const auto& w){ return w.running; });
                    report.payload.statusReport.metricB = totalDistance;
                    report.payload.statusReport.healthy = report.payload.statusReport.metricA == workers.size();

                    pipeChan.send(report);
                }
            }

            // Dispatcher assignments go only to the selected elevator worker.
            IPCEnvelope assignment{};
            while (dispToCar.receive(assignment, 0) ==
                   ChannelPollStatus::MESSAGE_READY)
            {
                if (assignment.header.type == MessageType::HALL_REQUEST_ASSIGN)
                {
                    const char target = assignment.payload.hallAssign.elevatorId;
                    if (!recalling) sendToWorker(target, assignment);
                }
                else if (assignment.header.type == MessageType::EMERGENCY_RECALL)
                {
                    broadcastToWorkers(assignment);
                }
            }

            // Maintenance faults go to the affected elevator worker.
            IPCEnvelope fault{};
            while (energyToCar.receive(fault, 0) ==
                   ChannelPollStatus::MESSAGE_READY)
            {
                if (fault.header.type == MessageType::FAULT_ALERT)
                {
                    sendToWorker(fault.payload.faultAlert.elevatorId, fault);
                }
                else if (fault.header.type == MessageType::EMERGENCY_RECALL)
                {
                    broadcastToWorkers(fault);
                }
            }

            // Collect telemetry from each independent car process.
            for (auto &worker : workers)
            {
                IPCEnvelope message{};

                while (worker.statusPipe.receive(message, 0) ==
                       ChannelPollStatus::MESSAGE_READY)
                {
                    if (message.header.type == MessageType::CAR_COMMAND_RESULT) {
                        message.header.receiver = ModuleId::SUPERVISOR;
                        pipeChan.send(message);
                        if (message.payload.carCommandResult.command == MessageType::HALL_REQUEST_ASSIGN) {
                            message.header.receiver = ModuleId::DISPATCHER;
                            if (!carToDisp.send(message)) std::cerr << "Assignment acknowledgement unavailable\n";
                        }
                        continue;
                    }
                    if (message.header.type != MessageType::ELEVATOR_TELEMETRY)
                    {
                        continue;
                    }

                    const auto &data = message.payload.telemetry;

                    auto dispatcherTelemetry = makeEnvelope(
                        MessageType::ELEVATOR_TELEMETRY,
                        ModuleId::CAR_CONTROLLER,
                        ModuleId::DISPATCHER,
                        sequence++);

                    dispatcherTelemetry.payload.telemetry = data;
                    carToDisp.send(dispatcherTelemetry);

                    auto guiTelemetry = makeEnvelope(
                        MessageType::ELEVATOR_TELEMETRY,
                        ModuleId::CAR_CONTROLLER,
                        ModuleId::SUPERVISOR,
                        sequence++);

                    guiTelemetry.payload.telemetry = data;

                    if (!pipeChan.send(guiTelemetry))
                    {
                        std::cerr << "WARNING: Failed to forward telemetry to Supervisor\n";
                    }

                    const uint64_t oldDistance =
                        worker.previous.totalDistanceTravelled;

                    const uint32_t floorsMoved =
                        data.totalDistanceTravelled >= oldDistance
                            ? static_cast<uint32_t>(
                                  data.totalDistanceTravelled - oldDistance)
                            : 0;

                    const auto now = std::chrono::steady_clock::now();
                    if (worker.lastTelemetry.time_since_epoch().count() != 0)
                    {
                        auto energyEvent = makeEnvelope(
                            MessageType::ENERGY_EVENT,
                            ModuleId::CAR_CONTROLLER,
                            ModuleId::ENERGY_MAINTENANCE,
                            sequence++);

                        energyEvent.payload.energyEvent.elevatorId = data.elevatorId;
                        energyEvent.payload.energyEvent.activityState = worker.previous.state;
                        worker.unsentMs += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now - worker.lastTelemetry).count());
                        worker.unsentTrips += static_cast<uint64_t>(data.completedTrips >= worker.previous.completedTrips ? data.completedTrips - worker.previous.completedTrips : 0);
                        worker.unsentFloors += floorsMoved;
                        auto &sample = energyEvent.payload.energyEvent;
                        sample.durationMs = static_cast<uint32_t>(worker.unsentMs);
                        sample.tripsCompleted = static_cast<uint32_t>(worker.unsentTrips);
                        sample.floorsMoved = static_cast<uint32_t>(worker.unsentFloors);
                        energyEvent.payload.energyEvent.currentFloor = data.currentFloor;
                        energyEvent.payload.energyEvent.emergencyRecallActive =
                            data.emergencyRecallActive;

                        if (carToEnergy.send(energyEvent))
                            worker.unsentMs = worker.unsentFloors = worker.unsentTrips = 0;
                    }

                    worker.lastTelemetry = now;
                    worker.previous.elevatorId = data.elevatorId;
                    worker.previous.currentFloor = data.currentFloor;
                    worker.previous.currentDirection = data.currentDirection;
                    worker.previous.state = data.state;
                    worker.previous.doorStatus = data.doorStatus;
                    worker.previous.occupancy = data.occupancy;
                    worker.previous.maxCapacity = data.maxCapacity;
                    worker.previous.available = data.available != 0;
                    worker.previous.emergencyRecallActive = data.emergencyRecallActive != 0;
                    worker.previous.activeAlgorithm = static_cast<SchedulingAlgorithm>(data.activeCarAlgorithm);
                    worker.previous.totalDistanceTravelled =
                        data.totalDistanceTravelled;
                    worker.previous.completedTrips = data.completedTrips;

                    totalDistance += floorsMoved;

                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // Graceful worker shutdown.
        // Graceful shutdown and guaranteed worker reaping.
        const bool workersReaped = shutdownWorkers(workers);

        if (!workersReaped)
        {
            std::cerr << "ERROR: Not all elevator workers were reaped.\n";
            return 6;
        }

        return 0;
    }


} // namespace elevator::car_controller
