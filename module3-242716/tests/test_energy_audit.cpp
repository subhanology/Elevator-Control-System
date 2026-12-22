#include "processes/Supervisor.h"
#include "signals/SignalHandler.h"
#include <cassert>
#include <csignal>
#include <fstream>
#include <dirent.h>
#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <unistd.h>
using namespace elevator;
using namespace elevator::ipc;
int main() {
    assert(signals::SignalHandler::installHandlers());
    processes::Supervisor s;
    assert(s.startAllModules());
    const auto target = ModuleId::ENERGY_MAINTENANCE;
    pid_t child = -1;
    for (auto m : s.getModuleStatuses()) if (m.module == target) {
        // Some Linux kernels omit task/<pid>/children. Read PPid instead.
        DIR* proc = ::opendir("/proc");
        assert(proc);
        while (auto* entry = ::readdir(proc)) {
            const auto pid = std::atoi(entry->d_name);
            if (pid <= 0) continue;
            std::ifstream status("/proc/"+std::to_string(pid)+"/status");
            std::string line;
            while (std::getline(status, line)) {
                if (line.rfind("PPid:", 0) == 0 && std::stoi(line.substr(5)) == m.pid)
                    child = pid;
            }
        }
        ::closedir(proc);
    }
    assert(child > 0);
    auto expectHealth = [&](bool expected) {
        auto pulse = makeEnvelope(MessageType::HEARTBEAT, ModuleId::SUPERVISOR, target);
        for (int i=0; i<40; ++i) {
            usleep(50000);
            assert(s.sendCommandToModule(target, pulse));
            IPCEnvelope reply{};
            for (int j=0; j<16 && s.receiveMessageFromModule(target, reply, 100)
                     == ChannelPollStatus::MESSAGE_READY; ++j) {
                if (reply.header.type != MessageType::STATUS_REPORT) continue;
                assert(reply.payload.statusReport.metricB == 1048576);
                if (reply.payload.statusReport.healthy == expected) return true;
                break;
            }
        }
        return false;
    };
    assert(expectHealth(true));
    assert(s.sendSignalToModule(target, SIGUSR2));
    assert(expectHealth(false));
    assert(s.sendSignalToModule(target, SIGINT));
    s.stopAllModules();
    assert(child > 0 && ::kill(child, 0) == -1 && errno == ESRCH);
    std::cout << "PASS: energy child, sample audit, fault signal and reap\n";
}
