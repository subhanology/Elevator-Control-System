#include <cassert>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <unistd.h>

#include "common/ElevatorState.h"
#include "common/Types.h"
#include "dispatcher/Dispatcher.h"
#include "energy_maintenance/EnergyMonitor.h"
#include "energy_maintenance/MaintenanceManager.h"
#include "persistence/DatabaseManager.h"

using namespace elevator;
using namespace elevator::dispatcher;
using namespace elevator::energy_maintenance;
using namespace elevator::persistence;

static void testSchemaAndAllSevenTables() {
    const std::string dbPath =
        "/tmp/b2_phase8_test_" + std::to_string(::getpid()) + ".db";
    std::error_code ec;
    std::filesystem::remove(dbPath, ec);
    std::filesystem::remove(dbPath + "-wal", ec);
    std::filesystem::remove(dbPath + "-shm", ec);

    DatabaseManager db(dbPath);
    assert(db.openAndInitialize());
    assert(db.isOpen());

    // 1. elevator_telemetry
    ElevatorSnapshot snapA{};
    snapA.elevatorId = 'A';
    snapA.currentFloor = 7;
    snapA.currentDirection = Direction::UP;
    snapA.state = ElevatorOperationalState::IDLE;
    snapA.doorStatus = DoorStatus::CLOSED;
    snapA.occupancy = 2;
    snapA.maxCapacity = 8;
    snapA.available = true;
    snapA.totalDistanceTravelled = 14;
    snapA.completedTrips = 3;
    assert(db.logElevatorTelemetry(snapA, 5000));

    // 2. hall_requests (insert + upsert completion)
    HallRequest h1{};
    h1.requestId = 1;
    h1.floor = 4;
    h1.direction = Direction::UP;
    h1.priority = 3;
    h1.assignedElevator = 'A';
    h1.requestTimestampMs = 1000;
    h1.assignmentTimestampMs = 1200;
    h1.completed = true;
    assert(db.upsertHallRequest(h1));

    HallRequest h2{};
    h2.requestId = 2;
    h2.floor = 9;
    h2.direction = Direction::DOWN;
    h2.priority = 5;
    h2.assignedElevator = '\0';
    h2.requestTimestampMs = 1500;
    h2.assignmentTimestampMs = 0;
    h2.completed = false;
    assert(db.upsertHallRequest(h2));

    // 3. cabin_requests
    CabinRequest c1{};
    c1.requestId = 10;
    c1.elevatorId = 'A';
    c1.destinationFloor = 8;
    c1.requestTimestampMs = 1300;
    c1.completed = false;
    assert(db.upsertCabinRequest(c1));

    c1.completed = true;
    assert(db.upsertCabinRequest(c1));

    // 4. energy_logs
    ElevatorEnergyMetrics em{};
    em.elevatorId = 'A';
    em.totalEstimatedEnergyKwh = 0.65;
    em.movingEnergyKwh = 0.60;
    em.idleEnergyKwh = 0.03;
    em.doorEnergyKwh = 0.02;
    em.floorsTravelled = 14;
    em.completedTrips = 3;
    assert(db.logEnergyMetrics(em, 5000));

    // 5. maintenance_logs (active fault + resolved fault)
    MaintenanceRecord mActive{};
    mActive.maintenanceId = 1;
    mActive.elevatorId = 'B';
    mActive.faultType = FaultType::SENSOR_MALFUNCTION;
    mActive.severity = 3;
    mActive.restrictsElevator = true;
    mActive.resolved = false;
    mActive.technicianAssigned = "Tech-1";
    mActive.description = "Leveling sensor drift";
    mActive.createdAtMs = 2000;
    assert(db.upsertMaintenanceRecord(mActive));

    MaintenanceRecord mDone{};
    mDone.maintenanceId = 2;
    mDone.elevatorId = 'C';
    mDone.faultType = FaultType::MAINTENANCE_WARNING;
    mDone.severity = 1;
    mDone.restrictsElevator = false;
    mDone.resolved = true;
    mDone.technicianAssigned = "Tech-2";
    mDone.description = "Routine check";
    mDone.createdAtMs = 1000;
    mDone.completedAtMs = 3000;
    assert(db.upsertMaintenanceRecord(mDone));

    // 6. algorithm_metrics
    DispatcherStats stats{};
    stats.activeAlgorithm = SchedulingAlgorithm::PRIORITY;
    stats.totalReceived = 2;
    stats.completedCount = 1;
    stats.averageWaitingTimeMs = 200.0;
    stats.maxWaitingTimeMs = 200;
    assert(db.logAlgorithmMetrics(stats, 14, 5000));

    // 7. system_events
    assert(db.logSystemEvent(ModuleId::SUPERVISOR, "TEST_EVENT", "INFO", "Persistence check", 5000));

    const TableRowCounts counts = db.getTableRowCounts();
    assert(counts.elevatorTelemetry == 1);
    assert(counts.hallRequests == 2);
    assert(counts.cabinRequests == 1);
    assert(counts.energyLogs == 1);
    assert(counts.maintenanceLogs == 2);
    assert(counts.algorithmMetrics == 1);
    assert(counts.systemEvents == 1);

    db.close();

    // Reopen and verify startup recovery
    DatabaseManager reopened(dbPath);
    assert(reopened.openAndInitialize());
    const RecoveryState recovered = reopened.recoverSystemState();
    assert(recovered.recoveredElevatorCount == 1);
    assert(recovered.elevatorSnapshots[0].elevatorId == 'A');
    assert(recovered.elevatorSnapshots[0].currentFloor == 7);
    assert(recovered.elevatorSnapshots[0].totalDistanceTravelled == 14);
    assert(recovered.elevatorSnapshots[0].completedTrips == 3);
    assert(recovered.unfinishedHallRequests.size() == 1);
    assert(recovered.unfinishedHallRequests[0].requestId == 2);
    assert(recovered.unfinishedHallRequests[0].floor == 9);
    assert(recovered.unresolvedFaultCount == 1);

    const auto recentEvents = reopened.getRecentSystemEvents(5);
    assert(recentEvents.size() == 1);
    assert(recentEvents[0].eventType == "TEST_EVENT");

    reopened.close();
    std::filesystem::remove(dbPath, ec);
    std::filesystem::remove(dbPath + "-wal", ec);
    std::filesystem::remove(dbPath + "-shm", ec);

    std::cout << "[PASS] testSchemaAndAllSevenTables\n";
}

static void testSqlInjectionSafetyWithPreparedStatements() {
    DatabaseManager memDb(":memory:");
    assert(memDb.openAndInitialize());

    const std::string maliciousDetails = "'; DROP TABLE system_events; --";
    assert(memDb.logSystemEvent(ModuleId::DISPATCHER, "INJECTION_TEST", "INFO", maliciousDetails, 9000));

    const TableRowCounts counts = memDb.getTableRowCounts();
    assert(counts.systemEvents == 1);

    const auto events = memDb.getRecentSystemEvents(1);
    assert(events.size() == 1);
    assert(events[0].details == maliciousDetails);

    memDb.close();
    std::cout << "[PASS] testSqlInjectionSafetyWithPreparedStatements\n";
}

int main() {
    testSchemaAndAllSevenTables();
    testSqlInjectionSafetyWithPreparedStatements();
    std::cout << "\nAll Phase 8 SQLite3 Persistence tests passed!\n";
    return 0;
}
