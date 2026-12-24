#include "processes/Supervisor.h"
#include "signals/SignalHandler.h"
#include <array>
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
    const auto car = ModuleId::CAR_CONTROLLER;
    const auto monitor = ModuleId::ENERGY_MAINTENANCE;
    std::array<TelemetryPayload,3> live{};
    EnergyMaintenanceUpdatePayload energy{};
    auto waitFor = [&](auto condition) {
        for (int i=0; i<500; ++i) {
            for (const auto& mod : s.getModuleStatuses()) {
                IPCEnvelope msg{};
                for (int n=0; n<32 && s.receiveMessageFromModule(mod.module,msg,0)
                    == ChannelPollStatus::MESSAGE_READY; ++n) {
                    if (msg.header.type == MessageType::ELEVATOR_TELEMETRY) {
                        auto t = msg.payload.telemetry;
                        live.at(t.elevatorId-'A') = t;
                    }
                    if (msg.header.type == MessageType::ENERGY_MAINTENANCE_UPDATE)
                        energy = msg.payload.energyMaintenanceUpdate;
                }
            }
            if (condition()) return true;
            usleep(20000);
        }
        return false;
    };
    for (char id : {'A','B','C'}) {
        auto cmd = makeEnvelope(MessageType::CABIN_DESTINATION,ModuleId::SUPERVISOR,car);
        cmd.payload.carControl.elevatorId = id;
        cmd.payload.carControl.floor = 10;
        assert(s.sendCommandToModule(car,cmd));
    }
    assert(waitFor([&]{for(auto t:live) if(t.currentFloor<3) return false; return true;}));
    assert(getpgid(live[0].workerPid)==getpgid(live[2].workerPid));
    assert(s.sendSignalToModule(monitor,SIGUSR2));
    assert(waitFor([&]{return energy.activeFaultCount==1 && !live[1].available;}));
    for(auto id : {ModuleId::DISPATCHER,car}) {
        auto cmd = makeEnvelope(MessageType::EMERGENCY_RECALL,ModuleId::SUPERVISOR,id);
        cmd.payload.emergencyRecall.activate=1;
        assert(s.sendCommandToModule(id,cmd));
    }
    auto arrived = [&](int i){return live[i].currentFloor==1 && live[i].emergencyRecallActive &&
        live[i].doorStatus==DoorStatus::CLOSED;};
    assert(waitFor([&]{return arrived(0) && arrived(2) && live[1].emergencyRecallActive;}));
    assert(live[1].currentFloor>1 && energy.activeFaultCount==1);
    auto fix=makeEnvelope(MessageType::RESOLVE_MAINTENANCE_FAULT,ModuleId::SUPERVISOR,monitor);
    fix.payload.maintenanceFaultCommand.maintenanceId=energy.records[0].maintenanceId;
    fix.payload.maintenanceFaultCommand.elevatorId='B';
    fix.payload.maintenanceFaultCommand.faultType=FaultType::MOTOR_MALFUNCTION;
    assert(s.sendCommandToModule(monitor,fix));
    assert(waitFor([&]{return arrived(1) && energy.activeFaultCount==0;}));
    assert(energy.energy[1].floorsTravelled>0);
    s.stopAllModules();
    assert(s.checkChildHealth()==0);
    std::cout<<"PASS: recall with a stalled car, energy updates, repair and recovery\n";
}
