#include "processes/EnergyRuntime.h"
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


namespace elevator::energy_maintenance
{

    using namespace elevator;
    using namespace elevator::ipc;
    using elevator::signals::SignalHandler;
    using elevator::sync::PosixLockGuard;
    using elevator::sync::PosixMutex;
    using elevator::sync::PosixSemaphore;
    using elevator::threads::ManagedPthread;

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

        auto history = maintenance.getHistory();
        // Keep the oldest running jobs visible even after many new reports.
        std::stable_sort(history.begin(), history.end(), [](const auto& a, const auto& b) {
            auto rank = [](const auto& r) { return r.resolved ? 0 : (r.allocated ? 2 : 1); };
            if (rank(a) != rank(b)) return rank(a) < rank(b);
            return a.maintenanceId > b.maintenanceId;
        });
        const auto active = maintenance.getActiveFaults();
        const auto resources = maintenance.getResourceSnapshot();

        payload.activeFaultCount =
            static_cast<uint32_t>(active.size());

        payload.historyCount =
            static_cast<uint32_t>(
                std::min(history.size(), ipc::kMaxMaintenanceRecords));


        for (std::size_t i = 0; i < payload.historyCount; ++i)
        {
            const auto &source = history[history.size() - 1 - i];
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

    namespace {
        volatile sig_atomic_t faultRequested = 0;
        void requestFault(int) { faultRequested = 1; }

        // Fork before starting either pthread. Only the audit thread uses the link.
        class AuditProcess {
            pid_t pid = -1;
            PipeChannel link;
        public:
            bool start(const std::string& dir) {
                PipeChannel requests, replies;
                if (!requests.create() || !replies.create()) return false;
                const int input = requests.readFd(), output = replies.writeFd();
                const auto in = std::to_string(input), out = std::to_string(output);
                const long limit = ::sysconf(_SC_OPEN_MAX);
                if (limit < 0) return false;
                pid = ::fork();
                if (pid < 0) return false;
                if (pid == 0) {
                    for (long fd = 3; fd < limit; ++fd)
                        if (fd != input && fd != output) ::close(fd);
                    ::execl("/proc/self/exe", "elevator_module_proc",
                            "--module", "energy_audit", "--pipe-read", in.c_str(),
                            "--pipe-write", out.c_str(), "--ipc-dir", dir.c_str(),
                            static_cast<char*>(nullptr));
                    ::_exit(127);
                }
                requests.closeRead();
                replies.closeWrite();
                // Move the two one-way channels without duplicating descriptor ownership.
                commands = std::move(requests);
                link = std::move(replies);
                IPCEnvelope ready{};
                return link.receive(ready, 3000) == ChannelPollStatus::MESSAGE_READY &&
                       ready.header.type == MessageType::PROCESS_READY &&
                       ready.payload.processReady.pid == pid;
            }

            bool sample(uint64_t total, uint64_t faults, uint64_t sequence, bool& healthy) {
                auto msg = makeEnvelope(MessageType::STATUS_REPORT, ModuleId::ENERGY_MAINTENANCE,
                                        ModuleId::ENERGY_MAINTENANCE, sequence);
                msg.payload.statusReport.metricA = total;
                msg.payload.statusReport.metricB = faults;
                IPCEnvelope result{};
                if (!commands.send(msg) ||
                    link.receive(result, 250) != ChannelPollStatus::MESSAGE_READY ||
                    result.header.type != MessageType::STATUS_REPORT ||
                    result.header.sequenceNumber != sequence ||
                    result.payload.statusReport.pid != pid) return false;
                healthy = result.payload.statusReport.healthy != 0;
                return true;
            }

            ~AuditProcess() {
                commands.closeAll();
                link.closeAll();
                if (pid <= 0) return;
                for (int i = 0; i < 30; ++i) {
                    const auto rc = ::waitpid(pid, nullptr, WNOHANG);
                    if (rc == pid || (rc < 0 && errno == ECHILD)) return;
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                ::kill(pid, SIGKILL);
                while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
            }
        private:
            PipeChannel commands;
        };
    }

    int runEnergyAudit(PipeChannel& channel) {
        auto ready = makeEnvelope(MessageType::PROCESS_READY, ModuleId::ENERGY_MAINTENANCE,
                                  ModuleId::ENERGY_MAINTENANCE);
        ready.payload.processReady.pid = ::getpid();
        if (!channel.send(ready)) return 2;
        uint64_t previousTotal = 0;
        while (!SignalHandler::isShutdownRequested()) {
            IPCEnvelope msg{};
            const auto status = channel.receive(msg, 100);
            if (status == ChannelPollStatus::TIMEOUT) continue;
            if (status == ChannelPollStatus::CLOSED_OR_EOF) break;
            if (status != ChannelPollStatus::MESSAGE_READY ||
                msg.header.type != MessageType::STATUS_REPORT) return 3;
            auto& report = msg.payload.statusReport;
            report.pid = ::getpid();
            // Cumulative energy must never decrease. Active faults degrade health.
            report.healthy = report.metricA >= previousTotal && report.metricB == 0;
            previousTotal = report.metricA;
            if (!channel.send(msg)) return 4;
        }
        return 0;
    }

    int runEnergyMaintenanceProcess(PipeChannel &pipeChan, const std::string &ipcDir)
    {
        struct sigaction action{};
        action.sa_handler = requestFault;
        sigemptyset(&action.sa_mask);
        if (::sigaction(SIGUSR2, &action, nullptr) != 0) return 1;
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

        maintenance.startJobPool();

        AuditProcess audit;
        if (!audit.start(ipcDir)) return 4;
        std::atomic<bool> auditHealthy{false}, auditFailed{false};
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

        bool healthy = false;
        if (!audit.sample(energySnapshot, activeFaults.size(), auditCycles.load()+1, healthy)) {
            auditFailed.store(true);
            break;
        }
        auditHealthy.store(healthy);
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
            if (auditFailed.load()) break;
            if (faultRequested)
            {
                faultRequested = 0;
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
                    report.payload.statusReport.healthy = auditHealthy.load();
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
                                                 event.tripsCompleted);
                    const int index = recallIndex(event.elevatorId);
                    if (index >= 0) {
                        auto &watch = recallWatches[static_cast<std::size_t>(index)];
                        if (event.durationMs == 0 && event.activityState == ElevatorOperationalState::OUT_OF_SERVICE) {
                            if (!watch.failureReported) {
                                maintenance.reportFault(event.elevatorId, FaultType::MOTOR_MALFUNCTION,
                                    "Car worker exited; restart required", "WorkerMonitor");
                                watch.failureReported = true;
                                watch.active = false;
                                publishFaultAlert(event.elevatorId, FaultType::MOTOR_MALFUNCTION);
                                publishMaintenanceSnapshot();
                            }
                        } else if (event.emergencyRecallActive != 0) {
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
                    if (!maintenance.isElevatorRestricted(config::kElevatorIds[i]))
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

        return auditFailed.load() ? 5 : 0;
    }
}
