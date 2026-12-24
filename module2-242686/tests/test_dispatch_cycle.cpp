#include "processes/Supervisor.h"
#include "signals/SignalHandler.h"
#include <cassert>
#include <csignal>
#include <iostream>
#include <unistd.h>
using namespace elevator;
using namespace elevator::ipc;
int main() {
    assert(signals::SignalHandler::installHandlers());
    processes::Supervisor s;
    assert(s.startAllModules());
    const auto target = ModuleId::DISPATCHER;
    assert(s.submitHallCallViaFifo(6, Direction::UP, 1));
    bool accepted = false, assigned = false;
    for (int i=0; i<250 && !assigned; ++i) {
        for (auto m : s.getModuleStatuses()) {
            IPCEnvelope msg{};
            for (int n=0; n<32 && s.receiveMessageFromModule(m.module, msg, 0)
                    == ChannelPollStatus::MESSAGE_READY; ++n) {
                if (m.module != target || msg.header.type != MessageType::DISPATCHER_STATS_UPDATE) continue;
                auto stats = msg.payload.dispatcherStatsUpdate;
                if (!accepted && stats.totalReceived) {
                    accepted = true;
                    assert(s.sendSignalToModule(target, SIGALRM));
                }
                if (stats.assignedCount) assigned = true;
            }
        }
        usleep(20000);
    }
    assert(s.sendSignalToModule(target, SIGINT));
    s.stopAllModules();
    assert(accepted && assigned);
    std::cout << "PASS: hall FIFO, alarm and assignment thread\n";
}
