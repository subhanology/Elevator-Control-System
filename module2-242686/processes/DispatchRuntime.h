#pragma once
#include "ipc/PipeChannel.h"
#include <string>
namespace elevator::dispatcher {
int runDispatcherProcess(ipc::PipeChannel& channel, const std::string& ipcDir);
int runRequestAllocationWorker(ipc::PipeChannel& channel);
}
