#include "dispatcher/Dispatcher.h"
#include <cassert>
using namespace elevator;
int main() {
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
