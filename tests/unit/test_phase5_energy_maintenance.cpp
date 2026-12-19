#include <cassert>
#include <cmath>
#include <iostream>
#include <vector>

#include "common/Types.h"
#include "energy_maintenance/BankerAlgorithm.h"
#include "energy_maintenance/DeadlockDetector.h"
#include "energy_maintenance/EnergyMonitor.h"
#include "energy_maintenance/MaintenanceManager.h"

using namespace elevator;
using namespace elevator::energy_maintenance;

static void testEnergyMonitorCalculations()
{
    EnergyCoefficients coeff{};
    coeff.movingEnergyPerFloorKwh = 0.05;
    coeff.movingEnergyPerSecondKwh = 0.01;
    coeff.idleEnergyPerSecondKwh = 0.002;
    coeff.doorOperationPerSecondKwh = 0.01;

    EnergyMonitor monitor(coeff);
    // 4 floors in 2000 ms -> 4*0.05 + 2.0*0.01 = 0.22 kWh
    monitor.recordActivity('A', ElevatorOperationalState::MOVING_UP, 2000, 4, 0);
    // 1000 ms door cycle -> 1.0*0.01 = 0.01 kWh, 1 trip completed
    monitor.recordActivity('A', ElevatorOperationalState::DOOR_OPEN, 1000, 0, 1);
    // 5000 ms idle -> 5.0*0.002 = 0.01 kWh
    monitor.recordActivity('A', ElevatorOperationalState::IDLE, 5000, 0, 0);

    const auto m = monitor.getElevatorMetrics('A');
    assert(m.floorsTravelled == 4);
    assert(m.completedTrips == 1);
    assert(std::fabs(m.totalEstimatedEnergyKwh - 0.24) < 1e-6);
    assert(std::fabs(m.energyPerTripKwh() - 0.24) < 1e-6);
    assert(std::fabs(m.energyPerFloorKwh() - 0.06) < 1e-6);
    std::cout << "[PASS] testEnergyMonitorCalculations\n";
}

static void testBankersAlgorithmSafeAndUnsafe()
{
    BankerAlgorithm banker;
    // Total: {3 Techs, 2 Bays, 2 Kits}
    const bool configured = banker.configure(
        {3, 3, 2},
        {"CarA", "CarB", "CarC"},
        {{2, 2, 1}, {2, 1, 2}, {1, 1, 1}},
        {{1, 0, 1}, {1, 1, 0}, {0, 0, 1}});
    assert(configured);

    const auto initialCheck = banker.checkSafety();
    assert(initialCheck.safe);
    assert(initialCheck.safeSequence.size() == 3);

    // Safe request: CarC requests {1, 1, 0}.
    // The request can be granted while preserving a safe execution sequence.
    const auto res1 = banker.requestResources(2, {1, 1, 0});
    assert(res1.granted && res1.safe);
    assert(res1.safeSequence.size() == 3);

    // Release exactly the resources granted to CarC.
    // CarC initially held {0, 0, 1}, so after the grant it holds {1, 1, 1}.
    assert(banker.releaseResources(2, {1, 1, 1}));

    // Unsafe request: CarB requests one technician.
    // The request is within the available resources and CarB's remaining need,
    // but granting it would leave the system in an unsafe state.
    const auto res2 = banker.requestResources(1, {1, 0, 0});
    assert(!res2.granted);
    assert(!res2.safe);

    std::cout << "[PASS] testBankersAlgorithmSafeAndUnsafe\n";
}

static void testDeadlockDetection()
{
    // Task 0 holds Tech, wants Bay; Task 1 holds Bay, wants Tech -> circular deadlock
    const auto resDeadlocked = DeadlockDetector::detect(
        {0, 0, 1},
        {"Task-0", "Task-1", "Task-2"},
        {{1, 0, 0}, {0, 1, 0}, {0, 0, 0}},
        {{0, 1, 0}, {1, 0, 0}, {0, 0, 0}});

    assert(resDeadlocked.deadlockDetected);
    assert(resDeadlocked.blockedTaskIndices.size() == 2);
    assert(resDeadlocked.blockedTaskIndices[0] == 0);
    assert(resDeadlocked.blockedTaskIndices[1] == 1);

    // Now provide 1 free Bay -> Task 0 completes, frees Tech -> Task 1 completes
    const auto resClear = DeadlockDetector::detect(
        {0, 1, 1},
        {"Task-0", "Task-1", "Task-2"},
        {{1, 0, 0}, {0, 1, 0}, {0, 0, 0}},
        {{0, 1, 0}, {1, 0, 0}, {0, 0, 0}});

    assert(!resClear.deadlockDetected);
    assert(resClear.blockedTaskIndices.empty());

    std::cout << "[PASS] testDeadlockDetection\n";
}

static void testFaultRestrictionsAndHistory()
{
    MaintenanceManager mgr;
    const uint64_t warnId =
        mgr.reportFault('A', FaultType::MAINTENANCE_WARNING, "Routine lubrication due");
    assert(warnId > 0);
    assert(!mgr.isElevatorRestricted('A'));

    const uint64_t critId =
        mgr.reportFault('B', FaultType::DOOR_MALFUNCTION, "Door optical sensor timeout");
    assert(critId > 0);
    assert(mgr.isElevatorRestricted('B'));
    assert(mgr.getActiveFaults().size() == 2);

    assert(mgr.resolveFault(critId));
    assert(!mgr.isElevatorRestricted('B'));
    assert(mgr.getActiveFaults().size() == 1);
    assert(mgr.getHistory().size() == 2);

    std::cout << "[PASS] testFaultRestrictionsAndHistory\n";
}

static void testMaintenanceManagerResourceAllocationAndRelease()
{
    MaintenanceManager mgr;

    const bool configured = mgr.configureResourcePool(
        {3, 3, 2},
        {"Elevator-A", "Elevator-B", "Elevator-C"},
        {{2, 2, 1},
         {2, 1, 2},
         {1, 1, 1}},
        {{1, 0, 1},
         {1, 1, 0},
         {0, 0, 1}});

    assert(configured);

    // Initial resource availability.
    const auto initial = mgr.getResourceSnapshot();
    assert((initial.available == ResourceVector{1, 2, 0}));

    // Elevator-A requests one additional service bay.
    const auto request =
        mgr.requestMaintenanceResources(0, {0, 1, 0});

    assert(request.granted);
    assert(request.safe);

    const auto allocated = mgr.getResourceSnapshot();

    // One service bay should now be allocated to Elevator-A.
    assert((allocated.available == ResourceVector{1, 1, 0}));
    assert((allocated.allocation[0] == ResourceVector{1, 1, 1}));

    // Release the exact resource requested.
    const bool released =
        mgr.releaseMaintenanceResources(0, {0, 1, 0});

    assert(released);

    const auto restored = mgr.getResourceSnapshot();

    // Resource state must return to its original values.
    assert((restored.available == initial.available));
    assert((restored.allocation[0] == initial.allocation[0]));

    std::cout
        << "[PASS] testMaintenanceManagerResourceAllocationAndRelease\n";
}

int main()
{
    testEnergyMonitorCalculations();
    testBankersAlgorithmSafeAndUnsafe();
    testDeadlockDetection();
    testFaultRestrictionsAndHistory();
    testMaintenanceManagerResourceAllocationAndRelease();

    std::cout << "\nAll Phase 5 Energy & Maintenance tests passed!\n";
    return 0;
}
