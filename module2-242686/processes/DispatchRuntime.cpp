#include "processes/DispatchRuntime.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>

#include "common/Config.h"
#include "common/IPCProtocol.h"
#include "common/Types.h"
#include "dispatcher/Dispatcher.h"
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


namespace elevator::dispatcher
{

    using namespace elevator;
    using namespace elevator::ipc;
    using elevator::signals::SignalHandler;
    using elevator::sync::PosixLockGuard;
    using elevator::sync::PosixMutex;
    using elevator::sync::PosixSemaphore;
    using elevator::threads::ManagedPthread;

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

        // One token per dispatch cycle, posted after earlier intake messages.
        PosixSemaphore cycles{0};

        // Pipe writes and sequence generation are shared by both threads.
        std::mutex resultWriteMutex;
        std::atomic<uint64_t> sequence{1};
        std::atomic<bool> stopping{false};

        auto sendResult = [&](IPCEnvelope &message)
        {
            std::lock_guard<std::mutex> lock(resultWriteMutex);
            return channel.send(message);
        };

        std::mutex snapshotMutex;
        auto publishDispatcherSnapshot = [&]()
        {
            std::lock_guard<std::mutex> guard(snapshotMutex);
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

                inboundCv.wait_for(lock, std::chrono::milliseconds(100), [&]()
                {
                    return stopping.load() || !inboundMessages.empty();
                });

                if (stopping.load() && inboundMessages.empty())
                    break;

                if (inboundMessages.empty()) continue;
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

                    snapshot.nextTargetFloor = data.nextTargetFloor;
                    for (int f = config::kMinFloor; f <= config::kMaxFloor; ++f) {
                        snapshot.pendingStops[f] = (data.pendingStopsMask & (1U << f)) != 0;
                        snapshot.pendingStopCount += snapshot.pendingStops[f];
                    }
                    const auto before = dispatcher.getStatistics().pendingCount;
                    dispatcher.updateElevatorTelemetry(snapshot);
                    const auto requests = dispatcher.getRequestHistory();
                    bool requestStateChanged = before != dispatcher.getStatistics().pendingCount;

                    // Telemetry is frequent (several messages per second).
                    // Publish a Dispatcher snapshot only when it actually
                    // completes a request; otherwise the Supervisor pipe can
                    // fill when a test/client is not consuming UI updates.
                    for (const auto &request : requests)
                    {
                        if (!request.acknowledged || request.completed || request.assignedElevator == '\0')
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

                case MessageType::CAR_COMMAND_RESULT:
                {
                    const auto& ack = message.payload.carCommandResult;
                    if (ack.command == MessageType::HALL_REQUEST_ASSIGN &&
                        dispatcher.assignmentReply(ack.requestId, ack.elevatorId, message.header.timestampMs,
                                                   ack.result == ErrorCode::OK))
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
                    if (dispatcher.retryUnanswered()) publishDispatcherSnapshot();
                    if (!cycles.post()) stopping.store(true);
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
            if (stopping.load()) break;
            if (!cycles.timedWait(100)) continue;
            if (stopping.load()) break;

            const auto assignments = dispatcher.dispatchAllAvailable();
            if (!assignments.empty()) publishDispatcherSnapshot();

            for (const auto &request : assignments)
            {
                auto assign = makeEnvelope(
                    MessageType::HALL_REQUEST_ASSIGN,
                    ModuleId::DISPATCHER,
                    ModuleId::CAR_CONTROLLER,
                    sequence.fetch_add(1));

                assign.header.timestampMs = request.assignmentTimestampMs;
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
                    cycles.post();
                    break;
                }
            }
            if (assignments.empty()) publishDispatcherSnapshot();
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
            cycles.post();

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
        cycles.post();

        if (intakeThread.joinable())
            intakeThread.join();

        assignmentThread.join();

        std::cout << "Dispatcher: intake and assignment threads stopped\n";

        return 0;
    }

    namespace {
        volatile sig_atomic_t cycleDue = 0;
        void onDispatchAlarm(int) { cycleDue = 1; }
    }

    int runDispatcherProcess(PipeChannel &pipeChan, const std::string &ipcDir)
    {
        struct sigaction action{};
        action.sa_handler = onDispatchAlarm;
        sigemptyset(&action.sa_mask);
        if (::sigaction(SIGALRM, &action, nullptr) != 0) return 1;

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
        bool recallPaused = false;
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
            if (cycleDue)
            {
                cycleDue = 0;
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
                    recallPaused = command.payload.emergencyRecall.activate != 0;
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

                if (telemetry.header.type == MessageType::ELEVATOR_TELEMETRY ||
                    telemetry.header.type == MessageType::CAR_COMMAND_RESULT)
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

                    if (recallPaused) continue;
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

                    if (recallPaused) continue;
                    if (!dispToCar.send(result))
                    {
                        std::cerr << "Dispatcher: FIFO failure, requeueing call\n";
                        auto nack = makeEnvelope(MessageType::CAR_COMMAND_RESULT,
                            ModuleId::DISPATCHER, ModuleId::DISPATCHER, sequence++, result.header.timestampMs);
                        auto& reply = nack.payload.carCommandResult;
                        reply.requestId = result.payload.hallAssign.requestId;
                        reply.elevatorId = result.payload.hallAssign.elevatorId;
                        reply.command = MessageType::HALL_REQUEST_ASSIGN;
                        reply.result = ErrorCode::IPC_ERROR;
                        if (!commandPipe.send(nack)) running = false;
                        dispToCar.openForWrite(10);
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

                        // The next snapshot replaces a delayed GUI update.
                        break;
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
}
