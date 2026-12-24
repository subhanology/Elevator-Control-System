#include "dispatcher/Dispatcher.h"
#include <cassert>
#include <iostream>
using namespace elevator;
int main() {
    for (auto policy : {SchedulingAlgorithm::FCFS, SchedulingAlgorithm::PRIORITY}) {
        dispatcher::Dispatcher batch(policy, 500);
        uint64_t up{}, down{};
        assert(batch.submitHallRequest(4, Direction::UP, 2, &up, 100) == ErrorCode::OK);
        assert(batch.submitHallRequest(7, Direction::DOWN, 2, &down, 100) == ErrorCode::OK);
        assert(batch.dispatchNext(200).value().requestId == up);
        batch.setEmergencyRecallActive(true);
        batch.setEmergencyRecallActive(true);
        batch.setEmergencyRecallActive(false);
        batch.setEmergencyRecallActive(false);
        assert(batch.waitingRequestSemaphoreValue() == 2);
        auto resumed = batch.dispatchAllAvailable(300);
        assert(resumed.size() == 2 && resumed[0].requestId == up && resumed[1].requestId == down);
        assert(batch.waitingRequestSemaphoreValue() == 0);
    }
    std::cout << "PASS: simultaneous calls and repeated recall commands\n";
    dispatcher::Dispatcher d(SchedulingAlgorithm::FCFS, 500);
    uint64_t id{};
    assert(d.submitHallRequest(5, Direction::UP, 1, &id, 100) == ErrorCode::OK);
    auto first = d.dispatchNext(200).value();
    assert(d.assignmentReply(id, first.assignedElevator, 200, false));
    assert(d.waitingRequestSemaphoreValue() == 1);
    auto second = d.dispatchNext(300).value();
    assert(!d.assignmentReply(id, first.assignedElevator, 200, false));
    assert(d.retryUnanswered(3300));
    auto third = d.dispatchNext(4000).value();
    assert(second.requestId == third.requestId);
    assert(d.assignmentReply(id, third.assignedElevator, 4000, true));
    assert(!d.retryUnanswered(8000));
    ElevatorSnapshot dead{};
    dead.elevatorId = third.assignedElevator;
    dead.available = false;
    d.updateElevatorTelemetry(dead);
    assert(d.dispatchNext(9000).value().assignedElevator != dead.elevatorId);
    d.setEmergencyRecallActive(true);
    assert(d.waitingRequestSemaphoreValue() == 0);
    assert(!d.dispatchNext(9100));
    assert(d.submitHallRequest(4, Direction::UP) == ErrorCode::ELEVATOR_UNAVAILABLE);
    d.setEmergencyRecallActive(false);
    assert(d.waitingRequestSemaphoreValue() == 1);
    assert(d.dispatchNext(9200).value().requestId == id);
}
