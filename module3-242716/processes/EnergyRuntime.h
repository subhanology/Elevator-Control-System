#pragma once
#include "ipc/PipeChannel.h"
#include <string>
namespace elevator::energy_maintenance {
int runEnergyMaintenanceProcess(ipc::PipeChannel& channel, const std::string& ipcDir);
}
