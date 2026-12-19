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
#include "dispatcher/Dispatcher.h"
#include "energy_maintenance/EnergyMonitor.h"
#include "energy_maintenance/MaintenanceManager.h"
#include "ipc/NamedFifo.h"
#include "ipc/PipeChannel.h"
#include "signals/SignalHandler.h"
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

namespace
{

    using namespace elevator;
    using namespace elevator::ipc;
    using elevator::signals::SignalHandler;
    using elevator::sync::PosixLockGuard;
    using elevator::sync::PosixMutex;
    using elevator::sync::PosixSemaphore;
    using elevator::threads::ManagedPthread;

    struct WorkerArgs
    {
        std::string role;
        int pipeReadFd = -1;
        int pipeWriteFd = -1;
        std::string ipcDir;
        char elevatorId = '\0';
    };

    bool parseArgs(int argc, char *argv[], WorkerArgs &out)
    {
        for (int i = 1; i + 1 < argc; i += 2)
        {
            const std::string flag = argv[i];
            const std::string val = argv[i + 1];

            if (flag == "--module")
            {
                out.role = val;
            }
            else if (flag == "--pipe-read")
            {
                out.pipeReadFd = std::atoi(val.c_str());
            }
            else if (flag == "--pipe-write")
            {
                out.pipeWriteFd = std::atoi(val.c_str());
            }
            else if (flag == "--ipc-dir")
            {
                out.ipcDir = val;
            }
            else if (flag == "--elevator-id" && !val.empty())
            {
                out.elevatorId = val[0];
            }
        }

        const bool commonArgsValid =
            !out.role.empty() &&
            out.pipeReadFd >= 0 &&
            out.pipeWriteFd >= 0;

        if (out.role == "car_worker")
        {
            return commonArgsValid &&
                   !out.ipcDir.empty() &&
                   (out.elevatorId == 'A' ||
                    out.elevatorId == 'B' ||
                    out.elevatorId == 'C');
        }

        return commonArgsValid && !out.ipcDir.empty();
    }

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
        car_controller::Elevator elevator(elevatorId);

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

        while (!SignalHandler::isShutdownRequested())
        {
            if (SignalHandler::consumeRealtimeRecall()) {
                // Signal handler only sets a sig_atomic_t flag; mutate elevator
                // state here in the normal worker loop, never in signal context.
                elevator.triggerEmergencyRecall();
            }

            IPCEnvelope command{};

            const auto result = channel.receive(command, 20);

            if (result == ChannelPollStatus::CLOSED_OR_EOF)
            {
                break;
            }

            if (result == ChannelPollStatus::MESSAGE_READY)
            {
                switch (command.header.type)
                {
                case MessageType::HALL_REQUEST_ASSIGN:
                    if (command.payload.hallAssign.elevatorId == elevatorId)
                    {
                        elevator.assignHallPickup(
                            command.payload.hallAssign.requestId,
                            command.payload.hallAssign.pickupFloor,
                            command.payload.hallAssign.requestedDirection);
                    }
                    break;

                case MessageType::CABIN_DESTINATION:
                    if (command.payload.carControl.elevatorId == elevatorId)
                    {
                        elevator.addCabinRequest(command.payload.carControl.floor);
                    }
                    break;

                case MessageType::BOARD_PASSENGER:
                    if (command.payload.carControl.elevatorId == elevatorId)
                    {
                        elevator.boardPassengers(command.payload.carControl.passengerCount);
                    }
                    break;

                case MessageType::ALIGHT_PASSENGER:
                    if (command.payload.carControl.elevatorId == elevatorId)
                    {
                        elevator.alightPassengers(command.payload.carControl.passengerCount);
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

                case MessageType::SHUTDOWN_COMMAND:
                    return 0;

                default:
                    break;
                }
            }

            // Each child owns and updates exactly one elevator.
            elevator.tick();

            const auto snapshot = elevator.getSnapshot();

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

            if (!channel.send(telemetry))
            {
                break;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(
                snapshot.doorStatus == DoorStatus::CLOSED ? 100 : 100));
        }

        return 0;
    }

    int runCarControllerProcess(PipeChannel &pipeChan, const std::string &ipcDir)
    {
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
        uint64_t totalTrips = 0;
        uint64_t totalDistance = 0;

        auto sendToWorker = [&](char elevatorId, const IPCEnvelope &message)
        {
            for (auto &worker : workers)
            {
                if (worker.id == elevatorId && worker.running)
                {
                    return worker.commandPipe.send(message);
                }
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

        while (!SignalHandler::isShutdownRequested())
        {

            bool unexpectedWorkerExit = false;

            for (auto &worker : workers)
            {
                if (worker.pid <= 0)
                    continue;

                const auto result = reapWorkerNonBlocking(worker);

                if (result == WorkerWaitResult::REAPED ||
                    result == WorkerWaitResult::ERROR)
                {
                    unexpectedWorkerExit = true;
                    break;
                }
            }

            if (unexpectedWorkerExit)
                break;

            // Forward emergency recall signals to all three car processes.
            if (SignalHandler::consumeUsr1())
            {
                auto recall = makeEnvelope(
                    MessageType::EMERGENCY_RECALL,
                    ModuleId::CAR_CONTROLLER,
                    ModuleId::CAR_CONTROLLER,
                    sequence++);

                recall.payload.emergencyRecall.activate = 1;
                recall.payload.emergencyRecall.recallFloor = config::kMinFloor;
                broadcastToWorkers(recall);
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
                    if (supervisorCommand.payload.emergencyRecall.activate != 0) {
                        if (gCarWorkerProcessGroup <= 0 ||
                            ::killpg(gCarWorkerProcessGroup, SignalHandler::recallSignal()) != 0) {
                            std::cerr << "Car Controller: killpg emergency recall failed: "
                                      << std::strerror(errno) << "\n";
                            broadcastToWorkers(supervisorCommand); // safe fallback
                        }
                    } else {
                        broadcastToWorkers(supervisorCommand); // clear is not a signal
                    }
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
                    report.payload.statusReport.metricA = workers.size();
                    report.payload.statusReport.metricB = totalDistance;
                    report.payload.statusReport.healthy = 1;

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
                    sendToWorker(target, assignment);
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

                    if (floorsMoved > 0 ||
                        data.state != worker.previous.state)
                    {
                        auto energyEvent = makeEnvelope(
                            MessageType::ENERGY_EVENT,
                            ModuleId::CAR_CONTROLLER,
                            ModuleId::ENERGY_MAINTENANCE,
                            sequence++);

                        energyEvent.payload.energyEvent.elevatorId = data.elevatorId;
                        energyEvent.payload.energyEvent.activityState = data.state;
                        energyEvent.payload.energyEvent.durationMs = 100;
                        energyEvent.payload.energyEvent.floorsMoved = floorsMoved;
                        energyEvent.payload.energyEvent.currentFloor = data.currentFloor;
                        energyEvent.payload.energyEvent.emergencyRecallActive =
                            data.emergencyRecallActive;

                        carToEnergy.send(energyEvent);
                    }

                    worker.previous.elevatorId = data.elevatorId;
                    worker.previous.currentFloor = data.currentFloor;
                    worker.previous.currentDirection = data.currentDirection;
                    worker.previous.state = data.state;
                    worker.previous.doorStatus = data.doorStatus;
                    worker.previous.occupancy = data.occupancy;
                    worker.previous.maxCapacity = data.maxCapacity;
                    worker.previous.available = data.available != 0;
                    worker.previous.totalDistanceTravelled =
                        data.totalDistanceTravelled;
                    worker.previous.completedTrips = data.completedTrips;

                    totalDistance += floorsMoved;
                    totalTrips = std::max(totalTrips, data.completedTrips);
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

    bool spawnRequestAllocationWorker(
        pid_t &workerPid,
        PipeChannel &commandPipe,
        PipeChannel &resultPipe,
        const std::string &ipcDir)
    {
        int toWorker[2] = {-1, -1};
        int fromWorker[2] = {-1, -1};

        if (::pipe(toWorker) != 0)
            return false;

        if (::pipe(fromWorker) != 0)
        {
            ::close(toWorker[0]);
            ::close(toWorker[1]);
            return false;
        }

        const pid_t pid = ::fork();

        if (pid < 0)
        {
            for (int fd : toWorker)
                ::close(fd);
            for (int fd : fromWorker)
                ::close(fd);
            return false;
        }

        if (pid == 0)
        {
            // Child: retain only command-read and result-write.
            const int readFd = toWorker[0];
            const int writeFd = fromWorker[1];

            const long maxFd = ::sysconf(_SC_OPEN_MAX);

            for (int fd = 3; fd < maxFd; ++fd)
            {
                if (fd != readFd && fd != writeFd)
                    ::close(fd);
            }

            const std::string readArg = std::to_string(readFd);
            const std::string writeArg = std::to_string(writeFd);

            ::execl(
                "/proc/self/exe",
                "elevator_module_proc",
                "--module", "request_allocator_worker",
                "--pipe-read", readArg.c_str(),
                "--pipe-write", writeArg.c_str(),
                "--ipc-dir", ipcDir.c_str(),
                static_cast<char *>(nullptr));

            ::_exit(127);
        }

        // Parent: retain command-write and result-read.
        ::close(toWorker[0]);
        ::close(fromWorker[1]);

        commandPipe = PipeChannel::adoptEnds(-1, toWorker[1]);
        resultPipe = PipeChannel::adoptEnds(fromWorker[0], -1);

        workerPid = pid;

        // Wait for the child to confirm successful startup.
        IPCEnvelope ready{};

        if (resultPipe.receive(ready, 3000) !=
                ChannelPollStatus::MESSAGE_READY ||
            ready.header.type != MessageType::PROCESS_READY ||
            ready.payload.processReady.pid != pid)
        {

            commandPipe.closeAll();
            resultPipe.closeAll();

            ::kill(pid, SIGTERM);

            int status = 0;
            while (::waitpid(pid, &status, 0) < 0 && errno == EINTR)
            {
            }

            workerPid = -1;
            return false;
        }

        return true;
    }

    int runRequestAllocationWorker(PipeChannel &channel)
    {
        dispatcher::Dispatcher dispatcher(
            SchedulingAlgorithm::PRIORITY, 500);

        // Shared state for the request-intake and assignment threads.
        std::mutex inboundMutex;
        std::condition_variable inboundCv;
        std::deque<IPCEnvelope> inboundMessages;

        std::mutex assignmentMutex;
        std::condition_variable assignmentCv;
        bool dispatchRequested = false;

        // Pipe writes and sequence generation are shared by both threads.
        std::mutex resultWriteMutex;
        std::atomic<uint64_t> sequence{1};
        std::atomic<bool> stopping{false};

        auto sendResult = [&](IPCEnvelope &message)
        {
            std::lock_guard<std::mutex> lock(resultWriteMutex);
            return channel.send(message);
        };

        auto publishDispatcherSnapshot = [&]()
        {
            const auto history = dispatcher.getRequestHistory();
            const auto stats = dispatcher.getStatistics();

            const auto nowMs =
                static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());

            for (const auto &request : history)
            {
                auto update = makeEnvelope(
                    MessageType::DISPATCHER_REQUEST_UPDATE,
                    ModuleId::DISPATCHER,
                    ModuleId::SUPERVISOR,
                    sequence.fetch_add(1));

                auto &data = update.payload.dispatcherRequestUpdate;

                data.requestId = request.requestId;
                data.floor = request.floor;
                data.direction = request.direction;
                data.priority = request.priority;
                data.assignedElevator = request.assignedElevator;

                data.status = request.completed
                                  ? 2
                                  : (request.assignedElevator != '\0' ? 1 : 0);

                const uint64_t endTime =
                    request.assignmentTimestampMs != 0
                        ? request.assignmentTimestampMs
                        : nowMs;

                data.waitingTimeMs =
                    endTime >= request.requestTimestampMs
                        ? endTime - request.requestTimestampMs
                        : 0;

                data.requestTimestampMs = request.requestTimestampMs;
                data.assignmentTimestampMs = request.assignmentTimestampMs;

                if (!sendResult(update))
                {
                    stopping.store(true);
                    return;
                }
            }

            auto statistics = makeEnvelope(
                MessageType::DISPATCHER_STATS_UPDATE,
                ModuleId::DISPATCHER,
                ModuleId::SUPERVISOR,
                sequence.fetch_add(1));

            auto &data = statistics.payload.dispatcherStatsUpdate;

            data.activeAlgorithm =
                static_cast<uint8_t>(stats.activeAlgorithm);

            data.totalReceived =
                static_cast<uint32_t>(stats.totalReceived);

            data.pendingCount =
                static_cast<uint32_t>(stats.pendingCount);

            data.assignedCount =
                static_cast<uint32_t>(stats.assignedCount);

            data.completedCount =
                static_cast<uint32_t>(stats.completedCount);

            data.averageWaitingTimeMs =
                static_cast<uint64_t>(stats.averageWaitingTimeMs);

            data.maxWaitingTimeMs = stats.maxWaitingTimeMs;

            if (!sendResult(statistics))
                stopping.store(true);
        };
        auto sendReady = [&]()
        {
            auto ready = makeEnvelope(
                MessageType::PROCESS_READY,
                ModuleId::DISPATCHER,
                ModuleId::DISPATCHER);

            ready.payload.processReady.pid = ::getpid();
            ready.payload.processReady.ppid = ::getppid();
            ready.payload.processReady.module = ModuleId::DISPATCHER;

            return channel.send(ready);
        };

        // J7: Dedicated thread for incoming requests and Dispatcher updates.
        std::thread intakeThread([&]()
                                 {
        while (true)
        {
            IPCEnvelope message{};

            {
                std::unique_lock<std::mutex> lock(inboundMutex);

                inboundCv.wait(lock, [&]()
                {
                    return stopping.load() || !inboundMessages.empty();
                });

                if (stopping.load() && inboundMessages.empty())
                    break;

                message = inboundMessages.front();
                inboundMessages.pop_front();
            }

            switch (message.header.type)
            {
                case MessageType::ELEVATOR_TELEMETRY:
                {
                    const auto &data = message.payload.telemetry;

                    ElevatorSnapshot snapshot{};
                    snapshot.elevatorId = data.elevatorId;
                    snapshot.currentFloor = data.currentFloor;
                    snapshot.currentDirection = data.currentDirection;
                    snapshot.state = data.state;
                    snapshot.doorStatus = data.doorStatus;
                    snapshot.occupancy = data.occupancy;
                    snapshot.maxCapacity = data.maxCapacity;
                    snapshot.available = data.available != 0;
                    snapshot.totalDistanceTravelled =
                        data.totalDistanceTravelled;
                    snapshot.completedTrips = data.completedTrips;
                    snapshot.emergencyRecallActive =
                        data.emergencyRecallActive != 0;

                    dispatcher.updateElevatorTelemetry(snapshot);
                    const auto requests = dispatcher.getRequestHistory();
                    bool requestStateChanged = false;

                    // Telemetry is frequent (several messages per second).
                    // Publish a Dispatcher snapshot only when it actually
                    // completes a request; otherwise the Supervisor pipe can
                    // fill when a test/client is not consuming UI updates.
                    for (const auto &request : requests)
                    {
                        if (request.completed || request.assignedElevator == '\0')
                            continue;

                        if (request.assignedElevator == snapshot.elevatorId &&
                            request.floor == snapshot.currentFloor &&
                            (snapshot.doorStatus == DoorStatus::OPEN ||
                             snapshot.doorStatus == DoorStatus::OPENING))
                        {
                            requestStateChanged =
                                dispatcher.markRequestCompleted(request.requestId) ||
                                requestStateChanged;
                        }
                    }

                    if (requestStateChanged)
                        publishDispatcherSnapshot();
                    break;
                }

                case MessageType::FAULT_ALERT:
{
    dispatcher.setMaintenanceRestriction(
        message.payload.faultAlert.elevatorId,
        message.payload.faultAlert.restrictAssignments != 0);

    publishDispatcherSnapshot();
    break;
}

                case MessageType::HALL_REQUEST_SUBMIT:
{
    const auto result = dispatcher.submitHallRequest(
        message.payload.hallSubmit.floor,
        message.payload.hallSubmit.direction,
        message.payload.hallSubmit.priority);

    if (result == ErrorCode::OK)
        publishDispatcherSnapshot();

    break;
}

                case MessageType::EMERGENCY_RECALL:
{
    dispatcher.setEmergencyRecallActive(
        message.payload.emergencyRecall.activate != 0);

    publishDispatcherSnapshot();
    break;
}

                case MessageType::HEARTBEAT:
                {
                    const auto stats = dispatcher.getStatistics();

                    auto report = makeEnvelope(
                        MessageType::STATUS_REPORT,
                         ModuleId::DISPATCHER,
                         ModuleId::SUPERVISOR,
                         sequence.fetch_add(1));

                    report.payload.statusReport.pid = ::getpid();
                    report.payload.statusReport.metricA =
                        stats.totalReceived;
                    report.payload.statusReport.metricB = 0;
                    report.payload.statusReport.healthy = 1;

                    if (!sendResult(report))
                        stopping.store(true);

                    break;
                }

                case MessageType::DISPATCH_CYCLE:
                {
                    // The intake thread signals the assignment thread
                    // only after processing preceding incoming messages.
                    {
                        std::lock_guard<std::mutex> lock(assignmentMutex);
                        dispatchRequested = true;
                    }

                    assignmentCv.notify_one();
                    break;
                }

                case MessageType::SET_DISPATCH_ALGORITHM:
                {
                     const auto rawAlgorithm =
                     message.payload.setDispatchAlgorithm.algorithm;
                     if (rawAlgorithm ==
                        static_cast<uint8_t>(SchedulingAlgorithm::FCFS) ||
                        rawAlgorithm ==
                        static_cast<uint8_t>(SchedulingAlgorithm::PRIORITY))
                        {
                            dispatcher.setSchedulingAlgorithm(
                                static_cast<SchedulingAlgorithm>(rawAlgorithm));
                                
                                publishDispatcherSnapshot();
                            }
                    break;
                }

case MessageType::REQUEST_COMPLETED:
{
    dispatcher.markRequestCompleted(
        message.payload.requestCompleted.requestId);

    publishDispatcherSnapshot();
    break;
}

                default:
                    break;
            }

            if (stopping.load())
                break;
        } });

        // J7 + J8: Dedicated assignment thread with a non-default 1 MB stack.
        ManagedPthread assignmentThread(
            "DispatcherAssignmentThread",
            1024U * 1024U);

        const bool assignmentStarted = assignmentThread.start([&]()
                                                              {
        while (true)
        {
            {
                std::unique_lock<std::mutex> lock(assignmentMutex);

                assignmentCv.wait(lock, [&]()
                {
                    return stopping.load() || dispatchRequested;
                });

                if (stopping.load())
                    break;

                dispatchRequested = false;
            }

            const auto assignments = dispatcher.dispatchAllAvailable();

            for (const auto &request : assignments)
            {
                auto assign = makeEnvelope(
                    MessageType::HALL_REQUEST_ASSIGN,
                    ModuleId::DISPATCHER,
                    ModuleId::CAR_CONTROLLER,
                    sequence.fetch_add(1));

                assign.payload.hallAssign.requestId = request.requestId;
                assign.payload.hallAssign.elevatorId =
                    request.assignedElevator;
                assign.payload.hallAssign.pickupFloor = request.floor;
                assign.payload.hallAssign.requestedDirection =
                    request.direction;
                assign.payload.hallAssign.priority = request.priority;

                if (!sendResult(assign))
                {
                    stopping.store(true);
                    inboundCv.notify_all();
                    assignmentCv.notify_all();
                    break;
                }
            }
            publishDispatcherSnapshot();
        } });

        if (!assignmentStarted)
        {
            stopping.store(true);
            inboundCv.notify_all();
            intakeThread.join();
            return 3;
        }

        // Wait briefly for ManagedPthread to inspect its actual running stack.
        for (int attempt = 0;
             attempt < 100 &&
             assignmentThread.observedActualStackSizeBytes() == 0;
             ++attempt)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        std::cout
            << "Dispatcher: assignment thread started; actual stack = "
            << assignmentThread.observedActualStackSizeBytes()
            << " bytes\n";

        if (!sendReady())
        {
            stopping.store(true);
            inboundCv.notify_all();
            assignmentCv.notify_all();

            intakeThread.join();
            assignmentThread.join();
            return 2;
        }

        // Main worker thread reads the command pipe and queues incoming messages.
        // Only this thread reads from the pipe.
        while (!stopping.load() &&
               !SignalHandler::isShutdownRequested())
        {
            IPCEnvelope message{};

            const auto status = channel.receive(message, 15);

            if (status == ChannelPollStatus::CLOSED_OR_EOF ||
                status == ChannelPollStatus::IO_ERROR ||
                status == ChannelPollStatus::INVALID_FRAME)
            {
                break;
            }

            if (status != ChannelPollStatus::MESSAGE_READY)
                continue;

            if (message.header.type == MessageType::SHUTDOWN_COMMAND)
                break;

            {
                std::lock_guard<std::mutex> lock(inboundMutex);
                inboundMessages.push_back(message);
            }

            inboundCv.notify_one();
        }

        // Graceful shutdown: wake both threads and wait for their completion.
        stopping.store(true);

        inboundCv.notify_all();
        assignmentCv.notify_all();

        if (intakeThread.joinable())
            intakeThread.join();

        assignmentThread.join();

        std::cout << "Dispatcher: intake and assignment threads stopped\n";

        return 0;
    }

    int runDispatcherProcess(PipeChannel &pipeChan, const std::string &ipcDir)
    {
        NamedFifo carToDisp(ipcDir + "/car_to_disp.fifo");
        NamedFifo energyToDisp(ipcDir + "/energy_to_disp.fifo");
        NamedFifo extToDisp(ipcDir + "/ext_to_disp.fifo");
        NamedFifo dispToCar(ipcDir + "/disp_to_car.fifo");

        if (!carToDisp.openForRead() ||
            !energyToDisp.openForRead() ||
            !extToDisp.openForRead() ||
            !dispToCar.openForWrite(3000))
        {
            return 2;
        }

        PipeChannel commandPipe;
        PipeChannel resultPipe;
        pid_t workerPid = -1;

        if (!spawnRequestAllocationWorker(
                workerPid, commandPipe, resultPipe, ipcDir))
        {
            std::cerr << "Dispatcher: failed to start allocation worker\n";
            return 3;
        }

        uint64_t sequence = 1;
        bool running = true;
        ::alarm(1);

        // Announce Dispatcher readiness only after its child is ready.
        auto ready = makeEnvelope(
            MessageType::PROCESS_READY,
            ModuleId::DISPATCHER,
            ModuleId::SUPERVISOR);

        ready.payload.processReady.pid = ::getpid();
        ready.payload.processReady.ppid = ::getppid();
        ready.payload.processReady.module = ModuleId::DISPATCHER;

        if (!pipeChan.send(ready))
            running = false;

        while (running && !SignalHandler::isShutdownRequested())
        {
            if (SignalHandler::consumeAlrm())
            {
                auto dispatchCycle = makeEnvelope(
                    MessageType::DISPATCH_CYCLE,
                    ModuleId::DISPATCHER,
                    ModuleId::DISPATCHER,
                    sequence++);

                if (!commandPipe.send(dispatchCycle))
                {
                    std::cerr
                        << "Dispatcher: failed to trigger dispatch cycle\n";
                    running = false;
                }

                if (running && !SignalHandler::isShutdownRequested())
                {
                    ::alarm(1);
                }
            }

            if (!running)
                break;

            IPCEnvelope command{};

            const auto pipeStatus = pipeChan.receive(command, 5);

            if (pipeStatus == ChannelPollStatus::CLOSED_OR_EOF ||
                pipeStatus == ChannelPollStatus::IO_ERROR)
            {
                break;
            }

            if (pipeStatus == ChannelPollStatus::MESSAGE_READY)
            {

                if (command.header.type == MessageType::SHUTDOWN_COMMAND)
                {
                    break;
                }

                if (command.header.type == MessageType::HEARTBEAT)
                {
                    if (!commandPipe.send(command))
                        break;
                }

                if (command.header.type == MessageType::EMERGENCY_RECALL)
                {
                    // Dispatcher owns request suspension/rejection only.
                    // The Supervisor independently notifies Car Controller,
                    // which signals the dedicated car-worker process group.
                    if (!commandPipe.send(command))
                        break;
                }

                if (command.header.type == MessageType::SET_DISPATCH_ALGORITHM ||
                    command.header.type == MessageType::REQUEST_COMPLETED)
                {
                    if (!commandPipe.send(command))
                        running = false;
                }
            }

            // Forward elevator telemetry to allocation worker.
            IPCEnvelope telemetry{};

            while (carToDisp.receive(telemetry, 0) ==
                   ChannelPollStatus::MESSAGE_READY)
            {

                if (telemetry.header.type ==
                    MessageType::ELEVATOR_TELEMETRY)
                {

                    if (!commandPipe.send(telemetry))
                    {
                        running = false;
                        break;
                    }
                }
            }

            // Forward maintenance restrictions.
            IPCEnvelope fault{};

            while (energyToDisp.receive(fault, 0) ==
                   ChannelPollStatus::MESSAGE_READY)
            {

                if (fault.header.type == MessageType::FAULT_ALERT)
                {

                    if (!commandPipe.send(fault))
                    {
                        running = false;
                        break;
                    }
                }
            }

            // Forward new hall requests.
            IPCEnvelope hall{};

            while (extToDisp.receive(hall, 0) ==
                   ChannelPollStatus::MESSAGE_READY)
            {

                if (hall.header.type == MessageType::HALL_REQUEST_SUBMIT)
                {

                    if (!commandPipe.send(hall))
                    {
                        running = false;
                        break;
                    }
                }
            }

            // Receive assignments and worker status.
            IPCEnvelope result{};

            while (resultPipe.receive(result, 0) ==
                   ChannelPollStatus::MESSAGE_READY)
            {

                if (result.header.type == MessageType::HALL_REQUEST_ASSIGN)
                {

                    if (!dispToCar.send(result))
                    {
                        std::cerr << "Dispatcher: assignment forwarding failed\n";
                    }
                }
                else if (result.header.type == MessageType::STATUS_REPORT ||
                         result.header.type == MessageType::DISPATCHER_REQUEST_UPDATE ||
                         result.header.type == MessageType::DISPATCHER_STATS_UPDATE)
                {
                    if (!pipeChan.send(result))
                    {
                        std::cerr
                            << "Dispatcher: failed to forward Supervisor update\n";

                        running = false;
                    }
                }
            }

            // Check whether the child exited unexpectedly.
            if (workerPid > 0)
            {
                int status = 0;
                const pid_t resultPid = ::waitpid(
                    workerPid, &status, WNOHANG);

                if (resultPid == workerPid ||
                    (resultPid < 0 && errno == ECHILD))
                {

                    workerPid = -1;
                    running = false;
                }
                else if (resultPid < 0 && errno != EINTR)
                {
                    running = false;
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }

        ::alarm(0);

        // Ask the child to exit gracefully.
        if (workerPid > 0)
        {
            auto shutdown = makeEnvelope(
                MessageType::SHUTDOWN_COMMAND,
                ModuleId::DISPATCHER,
                ModuleId::DISPATCHER);

            commandPipe.send(shutdown);

            int status = 0;
            bool reaped = false;

            // Graceful exit window: 1 second.
            const auto deadline =
                std::chrono::steady_clock::now() +
                std::chrono::milliseconds(1000);

            while (std::chrono::steady_clock::now() < deadline)
            {
                const pid_t result = ::waitpid(
                    workerPid, &status, WNOHANG);

                if (result == workerPid ||
                    (result < 0 && errno == ECHILD))
                {
                    reaped = true;
                    break;
                }

                if (result < 0 && errno != EINTR)
                    break;

                std::this_thread::sleep_for(
                    std::chrono::milliseconds(10));
            }

            // Escalate if graceful shutdown failed.
            if (!reaped)
            {
                ::kill(workerPid, SIGTERM);

                const auto termDeadline =
                    std::chrono::steady_clock::now() +
                    std::chrono::milliseconds(500);

                while (std::chrono::steady_clock::now() < termDeadline)
                {
                    const pid_t result = ::waitpid(
                        workerPid, &status, WNOHANG);

                    if (result == workerPid ||
                        (result < 0 && errno == ECHILD))
                    {
                        reaped = true;
                        break;
                    }

                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(10));
                }
            }

            if (!reaped)
            {
                ::kill(workerPid, SIGKILL);

                while (::waitpid(workerPid, &status, 0) < 0 &&
                       errno == EINTR)
                {
                }
            }

            std::cout << "Dispatcher: allocation worker reaped\n";
            workerPid = -1;
        }

        commandPipe.closeAll();
        resultPipe.closeAll();

        return 0;
    }

    bool trySendWithoutBlocking(const PipeChannel &channel, const IPCEnvelope &message)
    {
        static_assert(sizeof(IPCEnvelope) <= kMaxPipeAtomicBytes,
                      "IPC envelope must fit within the atomic pipe-write limit");
        const int fd = channel.writeFd();
        if (fd < 0)
            return false;

        pollfd descriptor{};
        descriptor.fd = fd;
        descriptor.events = POLLOUT;
        const int ready = ::poll(&descriptor, 1, 0);
        if (ready <= 0 || (descriptor.revents & POLLOUT) == 0)
            return false;

        return channel.send(message);
    }

    void fillMaintenanceSnapshot(
        ipc::EnergyMaintenanceUpdatePayload &payload,
        energy_maintenance::EnergyMonitor &energyMonitor,
        energy_maintenance::MaintenanceManager &maintenance,
        bool bankerResultAvailable, bool bankerSafe, uint64_t bankerTimeNs,
        bool deadlockResultAvailable, bool deadlockDetected,
        uint32_t deadlockedTaskCount, uint64_t deadlockTimeNs)
    {
        const auto energy = energyMonitor.getAllMetrics();

        for (std::size_t i = 0; i < energy.size(); ++i)
        {
            payload.energy[i].elevatorId = energy[i].elevatorId;

            payload.energy[i].totalKwh =
                energy[i].totalEstimatedEnergyKwh;

            payload.energy[i].movingKwh =
                energy[i].movingEnergyKwh;

            payload.energy[i].idleKwh =
                energy[i].idleEnergyKwh;

            payload.energy[i].doorKwh =
                energy[i].doorEnergyKwh;

            payload.energy[i].floorsTravelled =
                energy[i].floorsTravelled;

            payload.energy[i].completedTrips =
                energy[i].completedTrips;

            payload.energy[i].operatingCycles =
                energy[i].operatingCycles;
        }

        const auto history = maintenance.getHistory();
        const auto active = maintenance.getActiveFaults();
        const auto resources = maintenance.getResourceSnapshot();

        payload.activeFaultCount =
            static_cast<uint32_t>(active.size());

        payload.historyCount =
            static_cast<uint32_t>(
                std::min(history.size(), ipc::kMaxMaintenanceRecords));

        const std::size_t firstHistoryIndex =
            history.size() - payload.historyCount;
        for (std::size_t i = 0; i < payload.historyCount; ++i)
        {
            const auto &source = history[firstHistoryIndex + i];
            auto &target = payload.records[i];

            target.maintenanceId = source.maintenanceId;
            target.elevatorId = source.elevatorId;
            target.faultType = source.faultType;
            target.severity = source.severity;
            target.resolved = source.resolved ? 1 : 0;
            target.restrictsElevator =
                source.restrictsElevator ? 1 : 0;
            target.createdAtMs = source.createdAtMs;
            target.completedAtMs = source.completedAtMs;

            std::strncpy(
                target.description,
                source.description.c_str(),
                sizeof(target.description) - 1);

            std::strncpy(
                target.technician,
                source.technicianAssigned.c_str(),
                sizeof(target.technician) - 1);
        }

        payload.totalTechnicians = resources.total[0];
        payload.availableTechnicians = resources.available[0];

        payload.totalServiceBays = resources.total[1];
        payload.availableServiceBays = resources.available[1];

        payload.totalSpareParts = resources.total[2];
        payload.availableSpareParts = resources.available[2];

        payload.bankerResultAvailable = bankerResultAvailable ? 1 : 0;
        payload.bankerSafe = bankerSafe ? 1 : 0;
        payload.bankerTimeNs = bankerTimeNs;
        payload.deadlockResultAvailable = deadlockResultAvailable ? 1 : 0;
        payload.deadlockDetected = deadlockDetected ? 1 : 0;
        payload.deadlockedTaskCount = deadlockedTaskCount;
        payload.deadlockTimeNs = deadlockTimeNs;
    }

    int runEnergyMaintenanceProcess(PipeChannel &pipeChan, const std::string &ipcDir)
    {
        NamedFifo carToEnergy(ipcDir + "/car_to_energy.fifo");
        NamedFifo energyToDisp(ipcDir + "/energy_to_disp.fifo");
        NamedFifo energyToCar(ipcDir + "/energy_to_car.fifo");

        if (!carToEnergy.openForRead() ||
            !energyToDisp.openForWrite(3000) ||
            !energyToCar.openForWrite(3000))
        {
            return 2;
        }

        energy_maintenance::EnergyMonitor energyMonitor;
        energy_maintenance::MaintenanceManager maintenance;

        maintenance.configureResourcePool(
            {3, 3, 2},
            {"Elevator-A", "Elevator-B", "Elevator-C"},
            {{2, 2, 1},
             {2, 1, 2},
             {1, 1, 1}},
            {{1, 0, 1},
             {1, 1, 0},
             {0, 0, 1}});

        std::atomic<bool> workerStop{false};
        std::atomic<uint64_t> auditCycles{0};
        std::atomic<uint64_t> latestEnergyMilliKwh{0};

        struct RecallWatch {
            bool active = false;
            bool failureReported = false;
            int currentFloor = config::kMinFloor;
            std::chrono::steady_clock::time_point lastProgress =
                std::chrono::steady_clock::now();
        };
        std::array<RecallWatch, config::kElevatorCount> recallWatches{};
        auto recallIndex = [](char id) -> int {
            for (std::size_t i = 0; i < config::kElevatorIds.size(); ++i)
                if (config::kElevatorIds[i] == id) return static_cast<int>(i);
            return -1;
        };

        // Semaphore: each energy sample signals the maintenance thread.
        PosixSemaphore energySampleReady{0};

        // Both threads use an explicitly configured 1 MB stack.
        ManagedPthread energySamplingThread(
            "EnergySamplingThread",
            1024U * 1024U);

        ManagedPthread maintenanceThread(
            "MaintenanceThread",
            1024U * 1024U);

        // Thread 1: periodically sample energy consumption.
        if (!energySamplingThread.start([&]()
                                        {
    while (!workerStop.load() &&
           !SignalHandler::isShutdownRequested())
    {
        const double totalEnergy =
            energyMonitor.totalBuildingEstimatedEnergyKwh();

        latestEnergyMilliKwh.store(
            static_cast<uint64_t>(totalEnergy * 1000.0)
        );

        // Notify the maintenance thread that a fresh sample is ready.
        energySampleReady.post();

        std::this_thread::sleep_for(
            std::chrono::milliseconds(25)
        );
    } }))
        {
            return 3;
        }

        // Thread 2: wait for an energy sample, then audit maintenance records.
        if (!maintenanceThread.start([&]()
                                     {
    while (!workerStop.load() &&
           !SignalHandler::isShutdownRequested())
    {
        // Wait with a timeout so shutdown cannot leave this thread blocked.
        if (!energySampleReady.timedWait(100))
        {
            continue;
        }

        if (workerStop.load() ||
            SignalHandler::isShutdownRequested())
        {
            break;
        }

        // Read the latest energy snapshot and inspect active faults.
        const uint64_t energySnapshot =
            latestEnergyMilliKwh.load();

        const auto activeFaults =
            maintenance.getActiveFaults();

        // Keep these reads as part of the maintenance audit.
        (void)energySnapshot;
        (void)activeFaults;

        auditCycles.fetch_add(1);
    } }))
        {
            workerStop.store(true);
            energySampleReady.post();
            energySamplingThread.join();
            return 3;
        }

        for (int i = 0; i < 10; ++i)
        {
            if (energySamplingThread.observedActualStackSizeBytes() > 0 &&
                maintenanceThread.observedActualStackSizeBytes() > 0)
            {
                break;
            }

            std::this_thread::sleep_for(
                std::chrono::milliseconds(1));
        }

        std::cout
            << "Energy/Maintenance: sampling and maintenance threads started"
            << "\nEnergySamplingThread stack: "
            << energySamplingThread.observedActualStackSizeBytes()
            << " bytes"
            << "\nMaintenanceThread stack: "
            << maintenanceThread.observedActualStackSizeBytes()
            << " bytes"
            << std::endl;

        auto ready = makeEnvelope(MessageType::PROCESS_READY,
                                  ModuleId::ENERGY_MAINTENANCE,
                                  ModuleId::SUPERVISOR);
        ready.payload.processReady.pid = ::getpid();
        ready.payload.processReady.ppid = ::getppid();
        ready.payload.processReady.module = ModuleId::ENERGY_MAINTENANCE;
        if (!pipeChan.send(ready))
        {
            workerStop.store(true);

            // Wake the maintenance thread if it is waiting on the semaphore.
            energySampleReady.post();

            energySamplingThread.join();
            maintenanceThread.join();

            return 4;
        }

        uint64_t seq = 1;

        bool bankerResultAvailable = false;
        bool bankerSafe = false;
        uint64_t bankerTimeNs = 0;
        bool deadlockResultAvailable = false;
        bool deadlockDetected = false;
        uint32_t deadlockedTaskCount = 0;
        uint64_t deadlockTimeNs = 0;

        auto publishMaintenanceSnapshot = [&]()
        {
            auto update = makeEnvelope(
                MessageType::ENERGY_MAINTENANCE_UPDATE,
                ModuleId::ENERGY_MAINTENANCE,
                ModuleId::SUPERVISOR,
                seq++);

            fillMaintenanceSnapshot(
                update.payload.energyMaintenanceUpdate, energyMonitor, maintenance,
                bankerResultAvailable, bankerSafe, bankerTimeNs,
                deadlockResultAvailable, deadlockDetected,
                deadlockedTaskCount, deadlockTimeNs);

            // GUI snapshots are replaceable state, not commands. Never let a
            // full parent pipe block the worker or prevent graceful shutdown.
            (void)trySendWithoutBlocking(pipeChan, update);
        };

        auto publishFaultAlert = [&](char elevatorId, FaultType faultType)
        {
            auto alert = makeEnvelope(MessageType::FAULT_ALERT,
                ModuleId::ENERGY_MAINTENANCE, ModuleId::DISPATCHER, seq++);
            alert.payload.faultAlert.elevatorId = elevatorId;
            alert.payload.faultAlert.faultType = faultType;
            alert.payload.faultAlert.restrictAssignments =
                maintenance.isElevatorRestricted(elevatorId) ? 1 : 0;
            alert.payload.faultAlert.severity =
                alert.payload.faultAlert.restrictAssignments ? 3 : 1;
            (void)energyToDisp.send(alert);
            alert.header.receiver = ModuleId::CAR_CONTROLLER;
            (void)energyToCar.send(alert);
        };

        auto reportRecallFailure = [&](char elevatorId) {
            const uint64_t id = maintenance.reportFault(
                elevatorId, FaultType::MOTOR_MALFUNCTION,
                "Emergency Recall stalled: elevator made no progress toward Floor 1",
                "EmergencyRecallMonitor");
            if (id != 0) {
                publishFaultAlert(elevatorId, FaultType::MOTOR_MALFUNCTION);
                publishMaintenanceSnapshot();
                std::cerr << "[EMERGENCY RECALL] Elevator " << elevatorId
                          << " flagged: unable to complete recall" << std::endl;
            }
        };

        publishMaintenanceSnapshot();
        auto nextSnapshotAt = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(250);

        while (!SignalHandler::isShutdownRequested())
        {
            if (SignalHandler::consumeUsr2())
            {
                maintenance.reportFault('B', FaultType::MOTOR_MALFUNCTION,
                                        "SIGUSR2 simulated fault", "SignalHandler");
                publishFaultAlert('B', FaultType::MOTOR_MALFUNCTION);
                publishMaintenanceSnapshot();
            }

            IPCEnvelope cmd{};
            const auto pipeStatus = pipeChan.receive(cmd, 5);
            if (pipeStatus == ChannelPollStatus::CLOSED_OR_EOF)
            {
                break;
            }
            if (pipeStatus == ChannelPollStatus::MESSAGE_READY)
            {
                if (cmd.header.type == MessageType::SHUTDOWN_COMMAND)
                {
                    break;
                }
                else if (cmd.header.type == MessageType::HEARTBEAT)
                {
                    const auto totalEnergyMilliKwh = static_cast<uint64_t>(
                        energyMonitor.totalBuildingEstimatedEnergyKwh() * 1000.0);
                    auto report = makeEnvelope(MessageType::STATUS_REPORT,
                        ModuleId::ENERGY_MAINTENANCE, ModuleId::SUPERVISOR, seq++);
                    report.payload.statusReport.pid = ::getpid();
                    report.payload.statusReport.metricA = totalEnergyMilliKwh;
                    report.payload.statusReport.metricB =
                        energySamplingThread.observedActualStackSizeBytes();
                    report.payload.statusReport.healthy = 1;
                    (void)trySendWithoutBlocking(pipeChan, report);
                }
                else if (cmd.header.type == MessageType::REPORT_MAINTENANCE_FAULT)
                {
                    const auto &fault = cmd.payload.maintenanceFaultCommand;
                    const uint64_t id = maintenance.reportFault(
                        fault.elevatorId, fault.faultType,
                        "Fault reported from Energy & Maintenance GUI", "GUI-Operator");
                    if (id != 0)
                    {
                        publishFaultAlert(fault.elevatorId, fault.faultType);
                        publishMaintenanceSnapshot();
                    }
                }
                else if (cmd.header.type == MessageType::RESOLVE_MAINTENANCE_FAULT)
                {
                    const auto &fault = cmd.payload.maintenanceFaultCommand;
                    if (maintenance.resolveFault(fault.maintenanceId))
                    {
                        publishFaultAlert(fault.elevatorId, fault.faultType);
                        publishMaintenanceSnapshot();
                    }
                }
                else if (cmd.header.type == MessageType::RUN_BANKER_CHECK)
                {
                    const auto result = maintenance.checkResourceSafety();
                    bankerResultAvailable = true;
                    bankerSafe = result.safe;
                    bankerTimeNs = result.decisionTimeNs;
                    publishMaintenanceSnapshot();
                }
                else if (cmd.header.type == MessageType::RUN_DEADLOCK_CHECK)
                {
                    const auto resources = maintenance.getResourceSnapshot();
                    const auto result = energy_maintenance::DeadlockDetector::detect(
                        resources.available, resources.taskLabels,
                        resources.allocation, resources.need);
                    deadlockResultAvailable = true;
                    deadlockDetected = result.deadlockDetected;
                    deadlockedTaskCount = static_cast<uint32_t>(
                        result.blockedTaskIndices.size());
                    deadlockTimeNs = result.detectionTimeNs;
                    publishMaintenanceSnapshot();
                }
            }

            IPCEnvelope energyEvt{};
            while (carToEnergy.receive(energyEvt, 0) == ChannelPollStatus::MESSAGE_READY)
            {
                if (energyEvt.header.type == MessageType::ENERGY_EVENT)
                {
                    const auto &event = energyEvt.payload.energyEvent;
                    energyMonitor.recordActivity(event.elevatorId,
                                                 event.activityState,
                                                 event.durationMs,
                                                 event.floorsMoved,
                                                 0);
                    const int index = recallIndex(event.elevatorId);
                    if (index >= 0) {
                        auto &watch = recallWatches[static_cast<std::size_t>(index)];
                        if (event.emergencyRecallActive != 0) {
                            if (!watch.active) {
                                watch.active = true;
                                watch.failureReported = false;
                                watch.lastProgress = std::chrono::steady_clock::now();
                            }
                            if (event.floorsMoved > 0)
                                watch.lastProgress = std::chrono::steady_clock::now();
                            watch.currentFloor = event.currentFloor;
                            if (watch.currentFloor <= config::kMinFloor)
                                watch.active = false;
                        } else {
                            watch.active = false;
                            watch.failureReported = false;
                        }
                    }
                }
            }

            const auto now = std::chrono::steady_clock::now();
            for (std::size_t i = 0; i < recallWatches.size(); ++i) {
                auto &watch = recallWatches[i];
                if (watch.active && !watch.failureReported &&
                    watch.currentFloor > config::kMinFloor &&
                    now - watch.lastProgress > std::chrono::seconds(3)) {
                    watch.failureReported = true;
                    reportRecallFailure(config::kElevatorIds[i]);
                }
            }
            if (now >= nextSnapshotAt)
            {
                publishMaintenanceSnapshot();
                nextSnapshotAt = now + std::chrono::milliseconds(250);
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        workerStop.store(true);

        // Release the maintenance thread if it is waiting on the semaphore.
        energySampleReady.post();

        // Wait for both threads to finish cleanly.
        energySamplingThread.join();
        maintenanceThread.join();

        std::cout
            << "Energy/Maintenance: sampling and maintenance threads stopped"
            << "\nCompleted audit cycles: "
            << auditCycles.load()
            << std::endl;

        return 0;
    }

} // namespace

int main(int argc, char *argv[])
{
    if (!SignalHandler::installHandlers())
    {
        return 1;
    }

    WorkerArgs args{};
    if (!parseArgs(argc, argv, args))
    {
        std::cerr << "Invalid arguments to elevator_module_proc\n";
        return 1;
    }

    PipeChannel supervisorPipe = PipeChannel::adoptEnds(args.pipeReadFd, args.pipeWriteFd);

    if (args.role == "car_worker")
    {
        return runCarWorkerProcess(supervisorPipe, args.elevatorId);
    }
    if (args.role == "car_controller")
    {
        return runCarControllerProcess(supervisorPipe, args.ipcDir);
    }
    if (args.role == "dispatcher")
    {
        return runDispatcherProcess(supervisorPipe, args.ipcDir);
    }
    if (args.role == "request_allocator_worker")
    {
        return runRequestAllocationWorker(supervisorPipe);
    }
    if (args.role == "energy_maintenance")
    {
        return runEnergyMaintenanceProcess(supervisorPipe, args.ipcDir);
    }
    return 1;
}
