#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <sys/types.h>
#include <vector>

#include "common/IPCProtocol.h"
#include "common/Types.h"
#include "ipc/NamedFifo.h"
#include "ipc/PipeChannel.h"

namespace elevator::processes {

struct ChildProcessInfo {
    ModuleId module = ModuleId::CAR_CONTROLLER;
    std::string name;
    pid_t pid = -1;
    bool running = false;
    bool ready = false;
    int exitStatus = 0;
};

struct FifoTopologyPaths {
    std::string baseDir;
    std::string dispToCar;
    std::string carToDisp;
    std::string energyToDisp;
    std::string carToEnergy;
    std::string energyToCar;
    std::string extToDisp;
};

class Supervisor {
public:
    static constexpr std::size_t kManagedModuleCount = 3;

    explicit Supervisor(std::string workerExecutablePath = "");
    ~Supervisor();

    Supervisor(const Supervisor&) = delete;
    Supervisor& operator=(const Supervisor&) = delete;

    bool startAllModules();
    void stopAllModules();

    bool sendCommandToModule(ModuleId target, const ipc::IPCEnvelope& envelope);
    ipc::ChannelPollStatus receiveMessageFromModule(
        ModuleId source, ipc::IPCEnvelope& envelope, int timeoutMs = 0) const;
    bool submitHallCallViaFifo(int floor, Direction direction, int priority = 1);
    bool sendSignalToModule(ModuleId target, int signum);

    std::size_t checkChildHealth();
    bool allModulesRunning() const;
    std::array<ChildProcessInfo, kManagedModuleCount> getModuleStatuses() const;
    const FifoTopologyPaths& fifoPaths() const noexcept { return fifoPaths_; }
    pid_t supervisorPid() const noexcept { return supervisorPid_; }

private:
    static std::string resolveDefaultWorkerPath();
    bool setupFifoTopology();
    void cleanupFifoTopology();
    int indexForModule(ModuleId module) const noexcept;

    std::string workerExecutablePath_;
    pid_t supervisorPid_;
    FifoTopologyPaths fifoPaths_;

    std::array<ChildProcessInfo, kManagedModuleCount> children_;
    std::array<ipc::PipeChannel, kManagedModuleCount> parentToChildPipes_;
    std::array<ipc::PipeChannel, kManagedModuleCount> childToParentPipes_;
    ipc::NamedFifo extToDispWriter_;
};

}  // namespace elevator::processes
