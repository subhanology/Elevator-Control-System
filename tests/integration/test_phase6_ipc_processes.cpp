#include <cassert>
#include <chrono>
#include <csignal>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>
#include <array>
#include <set>
#include <cerrno>
#include <array>
#include <sys/wait.h>
#include <cstdlib>
#include "common/IPCProtocol.h"
#include "common/Types.h"
#include "ipc/NamedFifo.h"
#include "ipc/PipeChannel.h"
#include "processes/Supervisor.h"
#include "signals/SignalHandler.h"

using namespace elevator;
using namespace elevator::ipc;
using namespace elevator::processes;
using elevator::signals::SignalHandler;

static void testSignalHandlingFlags()
{
    assert(SignalHandler::installHandlers());
    SignalHandler::resetFlags();

    assert(!SignalHandler::isShutdownRequested());
    assert(!SignalHandler::consumeUsr1());
    assert(!SignalHandler::consumeUsr2());
    assert(!SignalHandler::consumeAlrm());

    ::raise(SIGUSR1);
    assert(SignalHandler::consumeUsr1());
    assert(!SignalHandler::consumeUsr1());

    ::raise(SIGUSR2);
    assert(SignalHandler::consumeUsr2());

    ::raise(SIGALRM);
    assert(SignalHandler::consumeAlrm());

    ::raise(SIGINT);
    assert(SignalHandler::isShutdownRequested());
    assert(SignalHandler::lastTerminationSignal() == SIGINT);

    SignalHandler::resetFlags();
    std::cout << "[PASS] testSignalHandlingFlags\n";
}

static void testUnnamedPipeFramingAndValidation()
{
    PipeChannel pipeChan;
    assert(pipeChan.create());

    auto env = makeEnvelope(MessageType::HALL_REQUEST_ASSIGN,
                            ModuleId::DISPATCHER,
                            ModuleId::CAR_CONTROLLER,
                            42,
                            12345);
    env.payload.hallAssign.requestId = 99;
    env.payload.hallAssign.elevatorId = 'A';
    env.payload.hallAssign.pickupFloor = 7;
    env.payload.hallAssign.requestedDirection = Direction::UP;

    assert(pipeChan.send(env));

    IPCEnvelope received{};
    assert(pipeChan.receive(received, 200) == ChannelPollStatus::MESSAGE_READY);
    assert(received.header.sequenceNumber == 42);
    assert(received.payload.hallAssign.requestId == 99);
    assert(received.payload.hallAssign.elevatorId == 'A');
    assert(received.payload.hallAssign.pickupFloor == 7);

    // Timeout check when empty
    assert(pipeChan.receive(received, 15) == ChannelPollStatus::TIMEOUT);

    // Corrupted magic rejection
    IPCEnvelope bad = env;
    bad.header.magic = 0xDEADBEEF;
    assert(::write(pipeChan.writeFd(), &bad, sizeof(bad)) == static_cast<ssize_t>(sizeof(bad)));
    assert(pipeChan.receive(received, 100) == ChannelPollStatus::INVALID_FRAME);

    std::cout << "[PASS] testUnnamedPipeFramingAndValidation\n";
}

static void testNamedFifoTransport()
{
    const std::string fifoPath =
        "/tmp/b2_test_fifo_" + std::to_string(::getpid()) + ".fifo";
    ::unlink(fifoPath.c_str());

    NamedFifo reader(fifoPath);
    assert(reader.createNode());
    assert(reader.openForRead());

    NamedFifo writer(fifoPath);
    assert(writer.openForWrite(500));

    auto env = makeEnvelope(MessageType::FAULT_ALERT,
                            ModuleId::ENERGY_MAINTENANCE,
                            ModuleId::DISPATCHER,
                            7);
    env.payload.faultAlert.elevatorId = 'C';
    env.payload.faultAlert.faultType = FaultType::SENSOR_MALFUNCTION;
    env.payload.faultAlert.restrictAssignments = 1;

    assert(writer.send(env));

    IPCEnvelope out{};
    assert(reader.receive(out, 200) == ChannelPollStatus::MESSAGE_READY);
    assert(out.header.sequenceNumber == 7);
    assert(out.payload.faultAlert.elevatorId == 'C');
    assert(out.payload.faultAlert.restrictAssignments == 1);

    writer.closeFd();
    reader.closeFd();
    reader.unlinkNode();

    std::cout << "[PASS] testNamedFifoTransport\n";
}


static void testDispatcherAssignmentAndTelemetryFifo()
{
    const std::string base =
        "/tmp/b2_s4_fifo_" + std::to_string(::getpid());

    const std::string assignmentPath =
        base + "_disp_to_car.fifo";

    const std::string telemetryPath =
        base + "_car_to_disp.fifo";

    // Dispatcher -> Car Controller FIFO
    NamedFifo carAssignmentReader(assignmentPath);
    NamedFifo dispatcherAssignmentWriter(assignmentPath);

    // Car Controller -> Dispatcher FIFO
    NamedFifo dispatcherTelemetryReader(telemetryPath);
    NamedFifo carTelemetryWriter(telemetryPath);

    // Create both FIFO nodes.
    assert(carAssignmentReader.createNode());
    assert(dispatcherTelemetryReader.createNode());

    // Open receiving ends first.
    assert(carAssignmentReader.openForRead());
    assert(dispatcherTelemetryReader.openForRead());

    // Open sending ends.
    assert(dispatcherAssignmentWriter.openForWrite(500));
    assert(carTelemetryWriter.openForWrite(500));

    // -------------------------------------------------
    // TEST 1: Dispatcher -> Car Controller assignment
    // -------------------------------------------------

    auto assignment = makeEnvelope(
        MessageType::HALL_REQUEST_ASSIGN,
        ModuleId::DISPATCHER,
        ModuleId::CAR_CONTROLLER,
        101);

    assignment.payload.hallAssign.requestId = 9001;
    assignment.payload.hallAssign.elevatorId = 'B';
    assignment.payload.hallAssign.pickupFloor = 6;
    assignment.payload.hallAssign.requestedDirection = Direction::UP;
    assignment.payload.hallAssign.priority = 2;

    assert(dispatcherAssignmentWriter.send(assignment));

    IPCEnvelope receivedAssignment{};

    assert(carAssignmentReader.receive(
        receivedAssignment, 1000) ==
        ChannelPollStatus::MESSAGE_READY);

    assert(receivedAssignment.header.type ==
           MessageType::HALL_REQUEST_ASSIGN);

    assert(receivedAssignment.header.sender ==
           ModuleId::DISPATCHER);

    assert(receivedAssignment.header.receiver ==
           ModuleId::CAR_CONTROLLER);

    assert(receivedAssignment.header.sequenceNumber == 101);

    assert(receivedAssignment.payload.hallAssign.requestId == 9001);
    assert(receivedAssignment.payload.hallAssign.elevatorId == 'B');
    assert(receivedAssignment.payload.hallAssign.pickupFloor == 6);
    assert(receivedAssignment.payload.hallAssign.requestedDirection ==
           Direction::UP);
    assert(receivedAssignment.payload.hallAssign.priority == 2);

    std::cout
        << "[PASS] Dispatcher assignment received by Car Controller through FIFO\n";

    // -------------------------------------------------
    // TEST 2: Car Controller -> Dispatcher telemetry
    // -------------------------------------------------

    auto telemetry = makeEnvelope(
        MessageType::ELEVATOR_TELEMETRY,
        ModuleId::CAR_CONTROLLER,
        ModuleId::DISPATCHER,
        102);

    telemetry.payload.telemetry.elevatorId = 'B';
    telemetry.payload.telemetry.currentFloor = 6;
    telemetry.payload.telemetry.currentDirection = Direction::UP;
    telemetry.payload.telemetry.state =
        ElevatorOperationalState::MOVING_UP;
    telemetry.payload.telemetry.doorStatus = DoorStatus::CLOSED;
    telemetry.payload.telemetry.occupancy = 3;
    telemetry.payload.telemetry.maxCapacity = 8;
    telemetry.payload.telemetry.available = 1;
    telemetry.payload.telemetry.totalDistanceTravelled = 25;
    telemetry.payload.telemetry.completedTrips = 4;

    assert(carTelemetryWriter.send(telemetry));

    IPCEnvelope receivedTelemetry{};

    assert(dispatcherTelemetryReader.receive(
        receivedTelemetry, 1000) ==
        ChannelPollStatus::MESSAGE_READY);

    assert(receivedTelemetry.header.type ==
           MessageType::ELEVATOR_TELEMETRY);

    assert(receivedTelemetry.header.sender ==
           ModuleId::CAR_CONTROLLER);

    assert(receivedTelemetry.header.receiver ==
           ModuleId::DISPATCHER);

    assert(receivedTelemetry.header.sequenceNumber == 102);

    assert(receivedTelemetry.payload.telemetry.elevatorId == 'B');
    assert(receivedTelemetry.payload.telemetry.currentFloor == 6);
    assert(receivedTelemetry.payload.telemetry.currentDirection ==
           Direction::UP);
    assert(receivedTelemetry.payload.telemetry.state ==
           ElevatorOperationalState::MOVING_UP);
    assert(receivedTelemetry.payload.telemetry.doorStatus ==
           DoorStatus::CLOSED);
    assert(receivedTelemetry.payload.telemetry.occupancy == 3);
    assert(receivedTelemetry.payload.telemetry.maxCapacity == 8);
    assert(receivedTelemetry.payload.telemetry.available == 1);
    assert(receivedTelemetry.payload.telemetry.totalDistanceTravelled == 25);
    assert(receivedTelemetry.payload.telemetry.completedTrips == 4);

    std::cout
        << "[PASS] Car Controller telemetry received by Dispatcher through FIFO\n";

    // Cleanup.
    dispatcherAssignmentWriter.closeFd();
    carAssignmentReader.closeFd();

    carTelemetryWriter.closeFd();
    dispatcherTelemetryReader.closeFd();

    carAssignmentReader.unlinkNode();
    dispatcherTelemetryReader.unlinkNode();

    std::cout
        << "[PASS] testDispatcherAssignmentAndTelemetryFifo\n";
}


static void testMultiProcessSupervisorAndCrossProcessIpc()
{
    Supervisor supervisor;
    assert(supervisor.startAllModules());
    assert(supervisor.allModulesRunning());
    assert(supervisor.checkChildHealth() == 3);

    const auto statuses = supervisor.getModuleStatuses();
    for (const auto &s : statuses)
    {
        assert(s.pid > 0);
        assert(s.ready);
    }

    // Verify three distinct, ready worker processes reported by Car Controller.
    pid_t carControllerPid = -1;
    for (const auto &status : statuses)
    {
        if (status.module == ModuleId::CAR_CONTROLLER)
        {
            carControllerPid = status.pid;
            break;
        }
    }
    assert(carControllerPid > 0);

    std::set<pid_t> workerPids;
    std::array<bool, 3> elevatorIdsSeen{{false, false, false}};
    const std::array<char, 3> expectedIds{{'A', 'B', 'C'}};

    for (std::size_t i = 0; i < expectedIds.size(); ++i)
    {
        IPCEnvelope registration{};
        assert(supervisor.receiveMessageFromModule(
                   ModuleId::CAR_CONTROLLER, registration, 2000) ==
               ChannelPollStatus::MESSAGE_READY);
        assert(registration.header.type == MessageType::STATUS_REPORT);
        assert(registration.header.sender == ModuleId::CAR_CONTROLLER);

        const auto &report = registration.payload.statusReport;
        const char elevatorId = static_cast<char>(report.metricA);
        assert(report.pid > 0);
        assert(report.metricB == static_cast<uint64_t>(carControllerPid));
        assert(report.healthy == 1);
        assert(elevatorId == expectedIds[i]);
        assert(workerPids.insert(static_cast<pid_t>(report.pid)).second);
        elevatorIdsSeen[i] = true;

        // Independently confirm that each reported worker PID is alive.
        assert(::kill(static_cast<pid_t>(report.pid), 0) == 0);
    }

    assert(workerPids.size() == 3);
    for (bool seen : elevatorIdsSeen)
    {
        assert(seen);
    }
    std::cout << "[PASS] Three distinct, ready car-worker processes verified\n";

    // Exercise cross-process FIFO pipeline: Supervisor -> Dispatcher -> CarController -> Energy
    assert(supervisor.submitHallCallViaFifo(4, Direction::UP, 3));
    assert(supervisor.submitHallCallViaFifo(7, Direction::DOWN, 5));
    assert(supervisor.sendSignalToModule(ModuleId::ENERGY_MAINTENANCE, SIGUSR2));

    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    assert(supervisor.allModulesRunning());

    supervisor.stopAllModules();
    assert(!supervisor.allModulesRunning());
    assert(supervisor.checkChildHealth() == 0);

    std::cout << "[PASS] testMultiProcessSupervisorAndCrossProcessIpc\n";
}

struct WorkerRegistration
{
    char elevatorId;
    pid_t pid;
};

static std::array<pid_t, 3> collectWorkerPids(
    Supervisor &supervisor,
    pid_t &carControllerPid)
{
    const auto statuses = supervisor.getModuleStatuses();
    carControllerPid = -1;

    for (const auto &status : statuses)
    {
        if (status.module == ModuleId::CAR_CONTROLLER)
        {
            carControllerPid = status.pid;
            break;
        }
    }

    assert(carControllerPid > 0);

    std::array<pid_t, 3> pids{};
    const std::array<char, 3> expectedIds{{'A', 'B', 'C'}};

    for (std::size_t i = 0; i < 3; ++i)
    {
        IPCEnvelope message{};

        assert(supervisor.receiveMessageFromModule(
                   ModuleId::CAR_CONTROLLER, message, 3000) ==
               ChannelPollStatus::MESSAGE_READY);

        assert(message.header.type == MessageType::STATUS_REPORT);

        const auto &report = message.payload.statusReport;

        assert(report.pid > 0);
        assert(report.metricA ==
               static_cast<uint64_t>(
                   static_cast<unsigned char>(expectedIds[i])));
        assert(report.metricB ==
               static_cast<uint64_t>(carControllerPid));
        assert(report.healthy == 1);

        pids[i] = static_cast<pid_t>(report.pid);
    }

    assert(pids[0] != pids[1]);
    assert(pids[1] != pids[2]);
    assert(pids[0] != pids[2]);

    return pids;
}

static bool waitForWorkersToDisappear(
    const std::array<pid_t, 3> &pids,
    int timeoutMs)
{
    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::milliseconds(timeoutMs);

    while (std::chrono::steady_clock::now() < deadline)
    {
        bool allGone = true;

        for (pid_t pid : pids)
        {
            if (::kill(pid, 0) == 0 || errno != ESRCH)
            {
                allGone = false;
                break;
            }
        }

        if (allGone)
            return true;

        std::this_thread::sleep_for(
            std::chrono::milliseconds(20));
    }

    return false;
}

// Test 1: Unexpected worker death must be detected and remaining
// workers must be cleaned up by the Car Controller.
static void testUnexpectedWorkerTermination()
{
    Supervisor supervisor;

    assert(supervisor.startAllModules());

    pid_t carControllerPid = -1;
    const auto workers =
        collectWorkerPids(supervisor, carControllerPid);

    assert(::kill(workers[0], SIGKILL) == 0);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    while (::kill(workers[0], 0) == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    assert(::kill(workers[0], 0) == -1 && errno == ESRCH);
    assert(::kill(workers[1], 0) == 0 && ::kill(workers[2], 0) == 0);
    supervisor.stopAllModules();
    assert(waitForWorkersToDisappear(workers, 6000));

    assert(!supervisor.allModulesRunning());
    assert(supervisor.checkChildHealth() == 0);

    std::cout
        << "[PASS] Unexpected worker termination and cleanup\n";
}

// Test 2: A stopped worker cannot process graceful shutdown.
// The Car Controller must escalate to SIGKILL and reap it.
static void testForcedWorkerShutdownEscalation()
{
    Supervisor supervisor;

    assert(supervisor.startAllModules());

    pid_t carControllerPid = -1;
    const auto workers =
        collectWorkerPids(supervisor, carControllerPid);

    // Suspend worker B so it cannot process SHUTDOWN_COMMAND
    // or act on SIGTERM.
    assert(::kill(workers[1], SIGSTOP) == 0);

    const auto startTime = std::chrono::steady_clock::now();

    auto shutdown = makeEnvelope(
        MessageType::SHUTDOWN_COMMAND,
        ModuleId::SUPERVISOR,
        ModuleId::CAR_CONTROLLER);

    assert(supervisor.sendCommandToModule(
        ModuleId::CAR_CONTROLLER, shutdown));

    assert(waitForWorkersToDisappear(workers, 6000));

    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - startTime)
            .count();

    // The stopped worker should require the configured
    // graceful and SIGTERM timeout windows before SIGKILL.
    assert(elapsed >= 1800);

    supervisor.stopAllModules();

    assert(!supervisor.allModulesRunning());
    assert(supervisor.checkChildHealth() == 0);

    std::cout
        << "[PASS] Forced worker termination and SIGKILL escalation\n";
}


static void testRealCarWorkerCommandAndTelemetryPipes()
{
    struct TestWorker
    {
        char id = '\0';
        pid_t pid = -1;
        PipeChannel commandPipe;
        PipeChannel statusPipe;
    };

    std::array<TestWorker, 3> workers{};

    const std::array<char, 3> ids{{'A', 'B', 'C'}};
    const std::array<int, 3> targetFloors{{3, 5, 7}};

    // Start three actual car_worker processes.
    for (std::size_t i = 0; i < workers.size(); ++i)
    {
        int commandFds[2];
        int statusFds[2];

        assert(::pipe(commandFds) == 0);
        assert(::pipe(statusFds) == 0);

        const pid_t pid = ::fork();
        assert(pid >= 0);

        if (pid == 0)
        {
            const int readFd = commandFds[0];
            const int writeFd = statusFds[1];

            ::close(commandFds[1]);
            ::close(statusFds[0]);

            // Keep only this worker's two pipe descriptors.
            const long maxFd = ::sysconf(_SC_OPEN_MAX);
            for (int fd = 3; fd < maxFd; ++fd)
            {
                if (fd != readFd && fd != writeFd)
                    ::close(fd);
            }

            const std::string readArg = std::to_string(readFd);
            const std::string writeArg = std::to_string(writeFd);
            const std::string idArg(1, ids[i]);

            ::execl("./elevator_module_proc",
                    "elevator_module_proc",
                    "--module", "car_worker",
                    "--pipe-read", readArg.c_str(),
                    "--pipe-write", writeArg.c_str(),
                    "--ipc-dir", "/tmp",
                    "--elevator-id", idArg.c_str(),
                    static_cast<char *>(nullptr));

            ::_exit(127);
        }

        ::close(commandFds[0]);
        ::close(statusFds[1]);

        workers[i].id = ids[i];
        workers[i].pid = pid;

        workers[i].commandPipe =
            PipeChannel::adoptEnds(-1, commandFds[1]);

        workers[i].statusPipe =
            PipeChannel::adoptEnds(statusFds[0], -1);
    }

    // Verify readiness and parent-child relationship.
    for (auto &worker : workers)
    {
        IPCEnvelope ready{};

        assert(worker.statusPipe.receive(ready, 3000) ==
               ChannelPollStatus::MESSAGE_READY);

        assert(ready.header.type == MessageType::PROCESS_READY);
        assert(ready.payload.processReady.pid == worker.pid);
        assert(ready.payload.processReady.ppid == ::getpid());
    }

    std::cout << "[PASS] Three real car workers started through fork/exec\n";

    // Send a different floor assignment to each worker.
    for (std::size_t i = 0; i < workers.size(); ++i)
    {
        auto command = makeEnvelope(
            MessageType::HALL_REQUEST_ASSIGN,
            ModuleId::CAR_CONTROLLER,
            ModuleId::CAR_CONTROLLER,
            i + 1);

        command.payload.hallAssign.requestId = 700 + i;
        command.payload.hallAssign.elevatorId = ids[i];
        command.payload.hallAssign.pickupFloor = targetFloors[i];
        command.payload.hallAssign.requestedDirection = Direction::UP;

        assert(workers[i].commandPipe.send(command));
    }

    std::cout << "[PASS] Individual commands sent to A, B and C\n";

    // Verify that each worker reports its own identity and reaches
    // its individually assigned floor.
    std::array<bool, 3> targetReached{{false, false, false}};

    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::seconds(20);

    while (std::chrono::steady_clock::now() < deadline)
    {
        for (std::size_t i = 0; i < workers.size(); ++i)
        {
            if (targetReached[i])
                continue;

            IPCEnvelope telemetry{};

            const auto result =
                workers[i].statusPipe.receive(telemetry, 20);

            if (result != ChannelPollStatus::MESSAGE_READY)
                continue;

            if (telemetry.header.type !=
                MessageType::ELEVATOR_TELEMETRY)
                continue;

            const auto &data = telemetry.payload.telemetry;

            // A worker must report its own elevator ID.
            assert(data.elevatorId == ids[i]);
            assert(data.workerPid == workers[i].pid);
            if (data.currentFloor == targetFloors[i]) {
                assert(data.movementStack == 1024U * 1024U);
                assert(data.doorStack == 1024U * 1024U);
            }

            if (data.currentFloor == targetFloors[i])
            {
                targetReached[i] = true;

                std::cout
                    << "[PASS] Worker " << ids[i]
                    << " reached assigned floor "
                    << targetFloors[i] << '\n';
            }
        }

        if (targetReached[0] &&
            targetReached[1] &&
            targetReached[2])
        {
            break;
        }
    }

    // Always send shutdown to all workers after the test.
    for (auto &worker : workers)
    {
        auto shutdown = makeEnvelope(
            MessageType::SHUTDOWN_COMMAND,
            ModuleId::CAR_CONTROLLER,
            ModuleId::CAR_CONTROLLER);

        assert(worker.commandPipe.send(shutdown));
    }

    // Reap all three worker processes.
    for (auto &worker : workers)
    {
        int status = 0;
        pid_t result;

        do
        {
            result = ::waitpid(worker.pid, &status, 0);
        }
        while (result < 0 && errno == EINTR);

        assert(result == worker.pid);
        assert(WIFEXITED(status));
        assert(WEXITSTATUS(status) == 0);
    }

    assert(targetReached[0]);
    assert(targetReached[1]);
    assert(targetReached[2]);

    std::cout
        << "[PASS] Parent received matching telemetry from A, B and C\n";

    std::cout
        << "[PASS] All three workers shut down and were reaped\n";

    std::cout
        << "[PASS] testRealCarWorkerCommandAndTelemetryPipes\n";
}


static void testSigintSafeModuleShutdown()
{
    Supervisor supervisor;

    // Start all three modules.
    assert(supervisor.startAllModules());
    assert(supervisor.allModulesRunning());
    assert(supervisor.checkChildHealth() == 3);

    // Capture Car Controller and its three worker PIDs.
    pid_t carControllerPid = -1;
    const auto workerPids =
        collectWorkerPids(supervisor, carControllerPid);

    assert(carControllerPid > 0);

    // Send actual SIGINT to the running Car Controller.
    assert(supervisor.sendSignalToModule(
        ModuleId::CAR_CONTROLLER, SIGINT));

    std::cout
        << "[INFO] SIGINT sent to Car Controller\n";

    // Its three workers must be gracefully shut down and reaped.
    assert(waitForWorkersToDisappear(workerPids, 6000));

    std::cout
        << "[PASS] Car Controller shut down and reaped all three workers\n";

    // Wait until Supervisor observes and reaps Car Controller.
    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::seconds(5);

    bool carControllerExitedCleanly = false;

    while (std::chrono::steady_clock::now() < deadline)
    {
        const std::size_t active =
            supervisor.checkChildHealth();

        const auto statuses = supervisor.getModuleStatuses();

        for (const auto &status : statuses)
        {
            if (status.module == ModuleId::CAR_CONTROLLER &&
                !status.running &&
                status.pid <= 0 &&
                status.exitStatus == 0)
            {
                carControllerExitedCleanly = true;
            }
        }

        if (carControllerExitedCleanly)
        {
            assert(active == 2);
            break;
        }

        std::this_thread::sleep_for(
            std::chrono::milliseconds(20));
    }

    assert(carControllerExitedCleanly);

    std::cout
        << "[PASS] SIGINT caused clean Car Controller process exit\n";

    // Shut down the remaining modules normally.
    supervisor.stopAllModules();

    assert(!supervisor.allModulesRunning());
    assert(supervisor.checkChildHealth() == 0);

    std::cout
        << "[PASS] Remaining modules shut down and were reaped\n";

    std::cout
        << "[PASS] testSigintSafeModuleShutdown\n";
}


int main()
{
    testSignalHandlingFlags();
    testUnnamedPipeFramingAndValidation();
    testNamedFifoTransport();
    testDispatcherAssignmentAndTelemetryFifo();
    testMultiProcessSupervisorAndCrossProcessIpc();

    testUnexpectedWorkerTermination();
    testForcedWorkerShutdownEscalation();
    testRealCarWorkerCommandAndTelemetryPipes();

    testSigintSafeModuleShutdown();

    std::cout << "\nAll Phase 6 Process Management & IPC tests passed!\n";
    return 0;
}
