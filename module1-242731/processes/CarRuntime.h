#pragma once
#include "ipc/PipeChannel.h"
#include <string>
namespace elevator::car_controller {
int runCarWorkerProcess(ipc::PipeChannel& channel, char elevatorId);
int runCarControllerProcess(ipc::PipeChannel& channel, const std::string& ipcDir);
}
