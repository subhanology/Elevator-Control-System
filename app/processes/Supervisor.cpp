#include "processes/Supervisor.h"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace elevator::processes {

namespace {

const char* moduleRoleArg(ModuleId module) noexcept {
    switch (module) {
        case ModuleId::CAR_CONTROLLER:     return "car_controller";
        case ModuleId::DISPATCHER:         return "dispatcher";
        case ModuleId::ENERGY_MAINTENANCE: return "energy_maintenance";
        default:                           return "unknown";
    }
}

const char* moduleDisplayName(ModuleId module) noexcept {
    switch (module) {
        case ModuleId::CAR_CONTROLLER:     return "CarControllerProcess";
        case ModuleId::DISPATCHER:         return "DispatcherProcess";
        case ModuleId::ENERGY_MAINTENANCE: return "EnergyMaintenanceProcess";
        default:                           return "UnknownProcess";
    }
}

}  // namespace

Supervisor::Supervisor(std::string workerExecutablePath)
    : workerExecutablePath_(workerExecutablePath.empty()
                                ? resolveDefaultWorkerPath()
                                : std::move(workerExecutablePath)),
      supervisorPid_(::getpid()) {
    constexpr std::array<ModuleId, kManagedModuleCount> kModules = {
        ModuleId::CAR_CONTROLLER,
        ModuleId::DISPATCHER,
        ModuleId::ENERGY_MAINTENANCE
    };
    for (std::size_t i = 0; i < kManagedModuleCount; ++i) {
        children_[i].module = kModules[i];
        children_[i].name = moduleDisplayName(kModules[i]);
    }
}

Supervisor::~Supervisor() {
    stopAllModules();
}

std::string Supervisor::resolveDefaultWorkerPath() {
    char exePath[PATH_MAX];
    std::memset(exePath, 0, sizeof(exePath));
    const ssize_t len = ::readlink("/proc/self/exe", exePath, sizeof(exePath) - 1);
    if (len > 0) {
        std::string fullPath(exePath, static_cast<std::size_t>(len));
        const std::size_t slash = fullPath.find_last_of('/');
        if (slash != std::string::npos) {
            return fullPath.substr(0, slash + 1) + "elevator_module_proc";
        }
    }
    return "./build/elevator_module_proc";
}

int Supervisor::indexForModule(ModuleId module) const noexcept {
    for (std::size_t i = 0; i < kManagedModuleCount; ++i) {
        if (children_[i].module == module) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool Supervisor::setupFifoTopology() {
    const auto nowTicks = std::chrono::steady_clock::now().time_since_epoch().count();
    fifoPaths_.baseDir = "/tmp/b2_elevator_ipc_" + std::to_string(supervisorPid_) +
                         "_" + std::to_string(nowTicks);

    if (::mkdir(fifoPaths_.baseDir.c_str(), 0777) != 0 && errno != EEXIST) {
        return false;
    }

    fifoPaths_.dispToCar = fifoPaths_.baseDir + "/disp_to_car.fifo";
    fifoPaths_.carToDisp = fifoPaths_.baseDir + "/car_to_disp.fifo";
    fifoPaths_.energyToDisp = fifoPaths_.baseDir + "/energy_to_disp.fifo";
    fifoPaths_.carToEnergy = fifoPaths_.baseDir + "/car_to_energy.fifo";
    fifoPaths_.energyToCar = fifoPaths_.baseDir + "/energy_to_car.fifo";
    fifoPaths_.extToDisp = fifoPaths_.baseDir + "/ext_to_disp.fifo";

    const std::array<std::string, 6> paths = {
        fifoPaths_.dispToCar,
        fifoPaths_.carToDisp,
        fifoPaths_.energyToDisp,
        fifoPaths_.carToEnergy,
        fifoPaths_.energyToCar,
        fifoPaths_.extToDisp
    };

    for (const auto& p : paths) {
        ipc::NamedFifo fifo(p);
        if (!fifo.createNode()) {
            cleanupFifoTopology();
            return false;
        }
    }
    return true;
}

void Supervisor::cleanupFifoTopology() {
    extToDispWriter_.closeFd();
    if (fifoPaths_.baseDir.empty()) {
        return;
    }

    const std::array<std::string, 6> paths = {
        fifoPaths_.dispToCar,
        fifoPaths_.carToDisp,
        fifoPaths_.energyToDisp,
        fifoPaths_.carToEnergy,
        fifoPaths_.energyToCar,
        fifoPaths_.extToDisp
    };
    for (const auto& p : paths) {
        if (!p.empty()) {
            ::unlink(p.c_str());
        }
    }
    ::rmdir(fifoPaths_.baseDir.c_str());
    fifoPaths_ = FifoTopologyPaths{};
}

bool Supervisor::startAllModules() {
    if (allModulesRunning()) {
        return true;
    }

    if (::access(workerExecutablePath_.c_str(), X_OK) != 0) {
        return false;
    }

    if (!setupFifoTopology()) {
        return false;
    }

    for (std::size_t i = 0; i < kManagedModuleCount; ++i) {
        if (!parentToChildPipes_[i].create() || !childToParentPipes_[i].create()) {
            stopAllModules();
            return false;
        }

        const int childReadFd = parentToChildPipes_[i].readFd();
        const int childWriteFd = childToParentPipes_[i].writeFd();

        const pid_t pid = ::fork();
        if (pid < 0) {
            stopAllModules();
            return false;
        }

        if (pid == 0) {
            // Child process: close parent's pipe ends and close unrelated siblings' pipes
            for (std::size_t j = 0; j < i; ++j) {
                parentToChildPipes_[j].closeAll();
                childToParentPipes_[j].closeAll();
            }
            parentToChildPipes_[i].closeWrite();
            childToParentPipes_[i].closeRead();

            std::string roleStr = moduleRoleArg(children_[i].module);
            std::string readFdStr = std::to_string(childReadFd);
            std::string writeFdStr = std::to_string(childWriteFd);
            std::string ipcDirStr = fifoPaths_.baseDir;

            std::vector<char*> argv;
            argv.push_back(const_cast<char*>(workerExecutablePath_.c_str()));
            argv.push_back(const_cast<char*>("--module"));
            argv.push_back(const_cast<char*>(roleStr.c_str()));
            argv.push_back(const_cast<char*>("--pipe-read"));
            argv.push_back(const_cast<char*>(readFdStr.c_str()));
            argv.push_back(const_cast<char*>("--pipe-write"));
            argv.push_back(const_cast<char*>(writeFdStr.c_str()));
            argv.push_back(const_cast<char*>("--ipc-dir"));
            argv.push_back(const_cast<char*>(ipcDirStr.c_str()));
            argv.push_back(nullptr);

            ::execv(workerExecutablePath_.c_str(), argv.data());
            ::_exit(127);
        }

        // Parent (Supervisor): close child's pipe ends
        parentToChildPipes_[i].closeRead();
        childToParentPipes_[i].closeWrite();

        children_[i].pid = pid;
        children_[i].running = true;
        children_[i].ready = false;
        children_[i].exitStatus = 0;
    }

    // Wait for PROCESS_READY handshake over each child's unnamed pipe
    for (std::size_t i = 0; i < kManagedModuleCount; ++i) {
        ipc::IPCEnvelope readyEnv{};
        const auto status = childToParentPipes_[i].receive(readyEnv, 3000);
        if (status != ipc::ChannelPollStatus::MESSAGE_READY ||
            readyEnv.header.type != ipc::MessageType::PROCESS_READY ||
            readyEnv.payload.processReady.pid != children_[i].pid ||
            readyEnv.payload.processReady.ppid != supervisorPid_) {
            stopAllModules();
            return false;
        }
        children_[i].ready = true;
    }

    extToDispWriter_ = ipc::NamedFifo(fifoPaths_.extToDisp);
    if (!extToDispWriter_.openForWrite(2000)) {
        stopAllModules();
        return false;
    }

    return true;
}

void Supervisor::stopAllModules() {
    // 1. Send graceful SHUTDOWN_COMMAND over unnamed pipes
    for (std::size_t i = 0; i < kManagedModuleCount; ++i) {
        if (children_[i].running && parentToChildPipes_[i].writeFd() >= 0) {
            auto env = ipc::makeEnvelope(ipc::MessageType::SHUTDOWN_COMMAND,
                                         ModuleId::SUPERVISOR,
                                         children_[i].module);
            parentToChildPipes_[i].send(env);
        }
    }

    // 2. Give children brief window to exit cleanly, then send SIGTERM if still alive
    const auto graceDeadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(600);
    while (std::chrono::steady_clock::now() < graceDeadline) {
        if (checkChildHealth() == 0) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }

    for (std::size_t i = 0; i < kManagedModuleCount; ++i) {
        if (children_[i].running && children_[i].pid > 0) {
            ::kill(children_[i].pid, SIGTERM);
        }
    }

    // 3. Reap all child processes via waitpid() so zero zombies remain
    for (std::size_t i = 0; i < kManagedModuleCount; ++i) {
        if (children_[i].pid > 0) {
            int rawStatus = 0;
            pid_t waited = -1;
            do {
                waited = ::waitpid(children_[i].pid, &rawStatus, 0);
            } while (waited < 0 && errno == EINTR);

            if (waited == children_[i].pid) {
                children_[i].exitStatus = WIFEXITED(rawStatus)
                                              ? WEXITSTATUS(rawStatus)
                                              : (WIFSIGNALED(rawStatus) ? (128 + WTERMSIG(rawStatus)) : -1);
            }
            children_[i].running = false;
            children_[i].ready = false;
            children_[i].pid = -1;
        }
        parentToChildPipes_[i].closeAll();
        childToParentPipes_[i].closeAll();
    }

    cleanupFifoTopology();
}

ipc::ChannelPollStatus Supervisor::receiveMessageFromModule(
    ModuleId source, ipc::IPCEnvelope& envelope, int timeoutMs) const {
    const int idx = indexForModule(source);
    if (idx < 0 || !children_[static_cast<std::size_t>(idx)].running) {
        return ipc::ChannelPollStatus::CLOSED_OR_EOF;
    }
    return childToParentPipes_[static_cast<std::size_t>(idx)].receive(
        envelope, timeoutMs);
}

bool Supervisor::sendCommandToModule(ModuleId target, const ipc::IPCEnvelope& envelope) {
    const int idx = indexForModule(target);
    if (idx < 0 || !children_[idx].running) {
        return false;
    }
    return parentToChildPipes_[idx].send(envelope);
}

bool Supervisor::submitHallCallViaFifo(int floor, Direction direction, int priority) {
    if (!extToDispWriter_.isOpen()) {
        return false;
    }
    auto env = ipc::makeEnvelope(ipc::MessageType::HALL_REQUEST_SUBMIT,
                                 ModuleId::SUPERVISOR,
                                 ModuleId::DISPATCHER);
    env.payload.hallSubmit.floor = floor;
    env.payload.hallSubmit.direction = direction;
    env.payload.hallSubmit.priority = priority;
    return extToDispWriter_.send(env);
}

bool Supervisor::sendSignalToModule(ModuleId target, int signum) {
    const int idx = indexForModule(target);
    if (idx < 0 || !children_[idx].running || children_[idx].pid <= 0) {
        return false;
    }
    return ::kill(children_[idx].pid, signum) == 0;
}

std::size_t Supervisor::checkChildHealth() {
    std::size_t activeCount = 0;
    for (std::size_t i = 0; i < kManagedModuleCount; ++i) {
        if (children_[i].running && children_[i].pid > 0) {
            int rawStatus = 0;
            const pid_t res = ::waitpid(children_[i].pid, &rawStatus, WNOHANG);
            if (res == children_[i].pid) {
                children_[i].running = false;
                children_[i].ready = false;
                children_[i].exitStatus = WIFEXITED(rawStatus)
                                              ? WEXITSTATUS(rawStatus)
                                              : -1;
                children_[i].pid = -1;
            } else if (res == 0) {
                ++activeCount;
            } else if (res < 0 && errno == ECHILD) {
                children_[i].running = false;
                children_[i].pid = -1;
            }
        }
    }
    return activeCount;
}

bool Supervisor::allModulesRunning() const {
    for (const auto& child : children_) {
        if (!child.running || child.pid <= 0) {
            return false;
        }
    }
    return true;
}

std::array<ChildProcessInfo, Supervisor::kManagedModuleCount>
Supervisor::getModuleStatuses() const {
    return children_;
}

}  // namespace elevator::processes
