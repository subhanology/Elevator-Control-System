#include "processes/Supervisor.h"
#include "signals/SignalHandler.h"
#include <array>
#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>
using namespace elevator;
using namespace elevator::ipc;
using namespace std::chrono_literals;
int main() {
    assert(signals::SignalHandler::installHandlers());
    processes::Supervisor s;
    assert(s.startAllModules());
    const auto module = ModuleId::CAR_CONTROLLER;
    std::array<TelemetryPayload, 3> cars{};
    std::array<bool, 3> seen{};
    auto drain = [&] {
        for (const auto& m : s.getModuleStatuses()) {
            IPCEnvelope msg{};
            for (int n = 0; n < 64 && s.receiveMessageFromModule(m.module, msg, 0) == ChannelPollStatus::MESSAGE_READY; ++n) {
                if (msg.header.type == MessageType::ELEVATOR_TELEMETRY && m.module == module) {
                    const auto& t = msg.payload.telemetry;
                    if (t.elevatorId >= 'A' && t.elevatorId <= 'C') {
                        cars[t.elevatorId - 'A'] = t;
                        seen[t.elevatorId - 'A'] = true;
                    }
                }
            }
        }
    };
    auto waitFor = [&](auto condition, int seconds) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        while(std::chrono::steady_clock::now() < end) {
            drain();
            if (condition()) return true;
            std::this_thread::sleep_for(25ms);
        }
        return false;
    };
    auto command = makeEnvelope(MessageType::SET_CAR_ALGORITHM, ModuleId::SUPERVISOR, module);
    command.payload.setDispatchAlgorithm.algorithm = static_cast<uint8_t>(SchedulingAlgorithm::SCAN);
    assert(s.sendCommandToModule(module, command));
    assert(waitFor([&]{
        for (int i=0;i<3;++i)
            if (!seen[i] || cars[i].activeCarAlgorithm != 0 || cars[i].workerPid <= 0 ||
                cars[i].movementStack != 1048576 || cars[i].doorStack != 1048576) return false;
        return true;
    }, 5));
    for (char id : {'A','B','C'}) {
        auto destination = makeEnvelope(MessageType::CABIN_DESTINATION, ModuleId::SUPERVISOR, module);
        destination.payload.carControl.elevatorId = id;
        destination.payload.carControl.floor = 8;
        assert(s.sendCommandToModule(module, destination));
    }
    assert(waitFor([&]{ for (const auto& car : cars) if (car.currentFloor < 4) return false; return true; }, 8));
    for (auto m : {ModuleId::DISPATCHER, module}) {
        auto recall = makeEnvelope(MessageType::EMERGENCY_RECALL, ModuleId::SUPERVISOR, m);
        recall.payload.emergencyRecall.activate = 1;
        recall.payload.emergencyRecall.recallFloor = 1;
        assert(s.sendCommandToModule(m, recall));
    }
    assert(waitFor([&]{ for (const auto& car : cars)
        if (!car.emergencyRecallActive || car.currentFloor != 1 || car.doorStatus != DoorStatus::CLOSED) return false;
        return true; }, 10));
    s.stopAllModules();
    assert(!s.allModulesRunning());
    std::cout << "PASS: live worker stacks, SCAN switch and coordinated recall to Floor 1\n";
}
