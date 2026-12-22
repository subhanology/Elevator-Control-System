#pragma once
#include "ipc/PipeChannel.h"
#include <string>
namespace elevator::energy_maintenance {
int runEnergyAudit(ipc::PipeChannel& channel);
int runEnergyMaintenanceProcess(ipc::PipeChannel& channel, const std::string& ipcDir);
}
