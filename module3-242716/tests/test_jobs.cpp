#include "energy_maintenance/MaintenanceManager.h"
#include <cassert>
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
}
