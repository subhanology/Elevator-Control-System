#include <cassert>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>

#include "car_controller/CarController.h"
#include "common/Config.h"
#include "common/ElevatorState.h"
#include "common/Types.h"
#include "dispatcher/Dispatcher.h"
#include "energy_maintenance/BankerAlgorithm.h"
#include "energy_maintenance/DeadlockDetector.h"
#include "energy_maintenance/EnergyMonitor.h"
#include "energy_maintenance/MaintenanceManager.h"
#include "gui/MainWindow.h"
#include "persistence/DatabaseManager.h"
#include "processes/Supervisor.h"
#include "signals/SignalHandler.h"
#include <QApplication>
#include "synchronization/SyncPrimitives.h"
#include "threads/ManagedPthread.h"

using namespace elevator;
using namespace elevator::car_controller;
using namespace elevator::dispatcher;
using namespace elevator::energy_maintenance;
using namespace elevator::gui;
using namespace elevator::persistence;
using namespace elevator::processes;
using namespace elevator::sync;
using namespace elevator::threads;

static void scenarioRushHourMultiCarDispatch() {
    CarController controller(15, 8);
    assert(controller.start());

    Dispatcher dispatcher(SchedulingAlgorithm::PRIORITY, 300);
    EnergyMonitor energyMonitor;

    auto prevSnaps = controller.getAllSnapshots();
    dispatcher.updateAllTelemetry(prevSnaps);

    uint64_t r1 = 0, r2 = 0, r3 = 0, r4 = 0;
    assert(dispatcher.submitHallRequest(3, Direction::UP, 1, &r1, 100) == ErrorCode::OK);
    assert(dispatcher.submitHallRequest(9, Direction::DOWN, 5, &r2, 150) == ErrorCode::OK);
    assert(dispatcher.submitHallRequest(6, Direction::UP, 3, &r3, 200) == ErrorCode::OK);
    assert(dispatcher.submitHallRequest(2, Direction::UP, 2, &r4, 250) == ErrorCode::OK);

    const auto batch = dispatcher.dispatchAllAvailable(300);
    assert(batch.size() == 4);

    for (const auto& req : batch) {
        assert(req.assignedElevator == 'A' ||
               req.assignedElevator == 'B' ||
               req.assignedElevator == 'C');
        assert(controller.assignHallRequest(
                   req.assignedElevator, req.requestId, req.floor, req.direction) ==
               ErrorCode::OK);
    }

    assert(controller.boardPassengers('A', 3) == ErrorCode::OK);
    assert(controller.submitCabinRequest('A', 8) == ErrorCode::OK);

    for (int step = 0; step < 45; ++step) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const auto currSnaps = controller.getAllSnapshots();
        for (std::size_t i = 0; i < config::kElevatorCount; ++i) {
            energyMonitor.syncFromSnapshot(prevSnaps[i], currSnaps[i], 20);
        }
        prevSnaps = currSnaps;
        dispatcher.updateAllTelemetry(currSnaps);

        if (controller.allElevatorsIdle()) {
            for (const auto& req : batch) {
                dispatcher.markRequestCompleted(req.requestId);
            }
            break;
        }
    }

    const auto stats = dispatcher.getStatistics(2000);
    assert(stats.totalReceived == 4);
    assert(stats.pendingCount == 0);
    assert(stats.completedCount == 4);
    assert(energyMonitor.totalBuildingEstimatedEnergyKwh() > 0.0);

    controller.stop();
    std::cout << "[PASS] scenarioRushHourMultiCarDispatch\n";
}

static void scenarioDynamicAlgorithmSwitchingUnderLoad() {
    CarController controller(15, 8);
    assert(controller.start());

    Dispatcher dispatcher(SchedulingAlgorithm::PRIORITY, 400);
    dispatcher.updateAllTelemetry(controller.getAllSnapshots());

    assert(dispatcher.submitHallRequest(4, Direction::UP, 4, nullptr, 100) == ErrorCode::OK);
    const auto d1 = dispatcher.dispatchNext(120);
    assert(d1.has_value());
    controller.assignHallRequest(d1->assignedElevator, d1->requestId, d1->floor, d1->direction);

    // Switch CarController from LOOK to SCAN and Dispatcher from PRIORITY to FCFS mid-run
    controller.setSchedulingAlgorithm(SchedulingAlgorithm::SCAN);
    dispatcher.setSchedulingAlgorithm(SchedulingAlgorithm::FCFS);
    assert(dispatcher.schedulingAlgorithm() == SchedulingAlgorithm::FCFS);

    assert(dispatcher.submitHallRequest(7, Direction::DOWN, 1, nullptr, 200) == ErrorCode::OK);
    assert(dispatcher.submitHallRequest(5, Direction::UP, 5, nullptr, 250) == ErrorCode::OK);

    const auto d2 = dispatcher.dispatchNext(260);
    assert(d2.has_value() && d2->floor == 7);  // Earlier arrival under FCFS
    controller.assignHallRequest(d2->assignedElevator, d2->requestId, d2->floor, d2->direction);

    const auto d3 = dispatcher.dispatchNext(270);
    assert(d3.has_value() && d3->floor == 5);
    controller.assignHallRequest(d3->assignedElevator, d3->requestId, d3->floor, d3->direction);

    std::this_thread::sleep_for(std::chrono::milliseconds(160));
    controller.stop();
    std::cout << "[PASS] scenarioDynamicAlgorithmSwitchingUnderLoad\n";
}

static void scenarioFaultRestrictionBankerDeadlockAndRecovery() {
    CarController controller(15, 8);
    assert(controller.start());

    Dispatcher dispatcher(SchedulingAlgorithm::PRIORITY, 500);
    MaintenanceManager maintenance;

    const uint64_t faultId = maintenance.reportFault(
        'B', FaultType::MOTOR_MALFUNCTION, "Hoist thermal fault", "Tech-Ahmad", 1000);
    assert(faultId > 0);
    assert(maintenance.isElevatorRestricted('B'));

    dispatcher.setMaintenanceRestriction('B', true);
    controller.setElevatorOutOfService('B', true);
    dispatcher.updateAllTelemetry(controller.getAllSnapshots());

    assert(dispatcher.submitHallRequest(8, Direction::DOWN, 5, nullptr, 1100) == ErrorCode::OK);
    const auto assigned = dispatcher.dispatchNext(1150);
    assert(assigned.has_value());
    assert(assigned->assignedElevator != 'B');

    // Banker's Algorithm check
    assert(maintenance.configureResourcePool(
        {3, 3, 2},
        {"CarA", "CarB", "CarC"},
        {{2, 2, 1}, {2, 1, 2}, {1, 1, 1}},
        {{1, 0, 1}, {1, 1, 0}, {0, 0, 1}}));
    const auto safeGrant = maintenance.requestMaintenanceResources(2, {1, 1, 0});
    assert(safeGrant.granted && safeGrant.safe);
    assert(maintenance.releaseMaintenanceResources(2, {1, 1, 0}));

    const auto unsafeGrant = maintenance.requestMaintenanceResources(1, {1, 0, 1});
    assert(!unsafeGrant.granted && !unsafeGrant.safe);

    // Deadlock detection check
    const auto dl = maintenance.runDeadlockDetection(
        {0, 0, 1},
        {"Task-0", "Task-1", "Task-2"},
        {{1, 0, 0}, {0, 1, 0}, {0, 0, 0}},
        {{0, 1, 0}, {1, 0, 0}, {0, 0, 0}});
    assert(dl.deadlockDetected);
    assert(dl.blockedTaskIndices.size() == 2);

    // Resolve fault and verify Car B is eligible again
    assert(maintenance.resolveFault(faultId, 1500));
    assert(!maintenance.isElevatorRestricted('B'));
    dispatcher.setMaintenanceRestriction('B', false);
    controller.setElevatorOutOfService('B', false);

    controller.stop();
    std::cout << "[PASS] scenarioFaultRestrictionBankerDeadlockAndRecovery\n";
}

static void scenarioEmergencyRecallAndCleanProcessShutdown() {
    Supervisor supervisor;
    assert(supervisor.startAllModules());
    assert(supervisor.allModulesRunning());

    assert(supervisor.submitHallCallViaFifo(6, Direction::UP, 4));
    for (auto module : {ModuleId::DISPATCHER, ModuleId::CAR_CONTROLLER}) {
        auto cmd = elevator::ipc::makeEnvelope(elevator::ipc::MessageType::EMERGENCY_RECALL,
                                               ModuleId::SUPERVISOR, module);
        cmd.payload.emergencyRecall.activate = 1;
        assert(supervisor.sendCommandToModule(module, cmd));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    assert(supervisor.allModulesRunning());

    supervisor.stopAllModules();
    assert(!supervisor.allModulesRunning());
    assert(supervisor.checkChildHealth() == 0);

    std::cout << "[PASS] scenarioEmergencyRecallAndCleanProcessShutdown\n";
}

static void scenarioPersistenceRecoveryAndGuiIntegration(int argc, char* argv[]) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }

    int appArgc = argc;
    char** appArgv = argv;
    QApplication app(appArgc, appArgv);

    const std::string dbPath =
        "/tmp/b2_phase11_e2e_" + std::to_string(::getpid()) + ".db";
    std::error_code ec;
    std::filesystem::remove(dbPath, ec);
    std::filesystem::remove(dbPath + "-wal", ec);
    std::filesystem::remove(dbPath + "-shm", ec);

    {
        MainWindow window(dbPath);
        window.show();
        app.processEvents();

        window.triggerHallCall(5, Direction::UP, 4);
        window.triggerCabinDestination('A', 7);
        window.triggerFaultSimulation('C', FaultType::MAINTENANCE_WARNING);

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            window.stepSimulationTick();
            app.processEvents();
            const auto progress = window.currentDatabaseCounts();
            if (progress.hallRequests == 1 && progress.cabinRequests == 1 &&
                progress.maintenanceLogs == 1 && progress.elevatorTelemetry >= 3) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        const auto counts = window.currentDatabaseCounts();
        assert(counts.hallRequests == 1);
        assert(counts.cabinRequests == 1);
        assert(counts.maintenanceLogs == 1);
        assert(counts.systemEvents >= 2);
        assert(counts.elevatorTelemetry >= 3);
    }

    // Reopen database in a fresh DatabaseManager and verify state recovery
    {
        DatabaseManager reopened(dbPath);
        assert(reopened.openAndInitialize());
        const auto recovered = reopened.recoverSystemState();
        assert(recovered.recoveredElevatorCount == 3);
        reopened.close();
    }

    std::filesystem::remove(dbPath, ec);
    std::filesystem::remove(dbPath + "-wal", ec);
    std::filesystem::remove(dbPath + "-shm", ec);

    std::cout << "[PASS] scenarioPersistenceRecoveryAndGuiIntegration\n";
}

int main(int argc, char* argv[]) {
    scenarioRushHourMultiCarDispatch();
    scenarioDynamicAlgorithmSwitchingUnderLoad();
    scenarioFaultRestrictionBankerDeadlockAndRecovery();
    scenarioEmergencyRecallAndCleanProcessShutdown();
    scenarioPersistenceRecoveryAndGuiIntegration(argc, argv);

    std::cout << "\nAll Phase 11 Full System Integration & End-to-End Scenarios passed!\n";
    return 0;
}
