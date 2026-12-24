#include "energy_maintenance/MaintenanceManager.h"
#include <cassert>
#include <iostream>
#include <thread>
using namespace elevator;
int main() {
    energy_maintenance::MaintenanceManager m;
    m.startJobPool();
    auto report = [&](char id){ m.reportFault(id, FaultType::MOTOR_MALFUNCTION, "motor", "test"); };
    std::thread a(report,'A'), b(report,'B'), c(report,'C');
    a.join(); b.join(); c.join();
    auto jobs = m.getHistory();
    assert(jobs.size()==3 && jobs[0].allocated && jobs[1].allocated && !jobs[2].allocated);
    assert(!m.resolveFault(jobs[2].maintenanceId));
    assert(m.resolveFault(jobs[0].maintenanceId));
    assert(m.getHistory()[2].allocated);
    assert(m.resolveFault(jobs[1].maintenanceId) && m.resolveFault(jobs[2].maintenanceId));
    auto pool = m.getResourceSnapshot();
    assert(pool.total == pool.available);
    auto motor = m.reportFault('B', FaultType::MOTOR_MALFUNCTION, "motor");
    auto door = m.reportFault('B', FaultType::DOOR_MALFUNCTION, "door");
    assert(motor && door && motor != door);
    assert(!m.resolveFault(door));
    assert(m.resolveFault(motor));
    assert(m.isElevatorRestricted('B'));
    assert(!m.resolveFault(motor));
    assert(m.resolveFault(door));
    assert(!m.isElevatorRestricted('B'));
    assert(m.getResourceSnapshot().available == pool.total);
    std::cout << "PASS: same-car repairs retain restrictions and release resources once\n";
}
