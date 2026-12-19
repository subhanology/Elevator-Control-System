#include <cassert>
#include <iostream>
#include <vector>

#include "common/ElevatorState.h"
#include "common/Types.h"
#include "dispatcher/AssignmentEngine.h"
#include "dispatcher/Dispatcher.h"
#include "dispatcher/RequestQueue.h"

using namespace elevator;
using namespace elevator::dispatcher;

static void testHallButtonValidation()
{
    RequestQueue queue;
    assert(queue.enqueue(0, Direction::UP, 1, 100) == ErrorCode::INVALID_FLOOR);
    assert(queue.enqueue(11, Direction::DOWN, 1, 100) == ErrorCode::INVALID_FLOOR);
    assert(queue.enqueue(1, Direction::DOWN, 1, 100) == ErrorCode::INVALID_DIRECTION);
    assert(queue.enqueue(10, Direction::UP, 1, 100) == ErrorCode::INVALID_DIRECTION);
    assert(queue.enqueue(5, Direction::NONE, 1, 100) == ErrorCode::INVALID_DIRECTION);

    assert(queue.enqueue(1, Direction::UP, 1, 100) == ErrorCode::OK);
    assert(queue.enqueue(10, Direction::DOWN, 1, 100) == ErrorCode::OK);
    assert(queue.enqueue(5, Direction::UP, 2, 100) == ErrorCode::OK);
    std::cout << "[PASS] testHallButtonValidation\n";
}

static void testFcfsAndPriorityWithAging()
{
    Dispatcher fcfs(SchedulingAlgorithm::FCFS, 500);
    uint64_t r1 = 0, r2 = 0, r3 = 0;
    assert(fcfs.submitHallRequest(2, Direction::UP, 1, &r1, 100) == ErrorCode::OK);
    assert(fcfs.submitHallRequest(8, Direction::DOWN, 5, &r2, 200) == ErrorCode::OK);
    const auto firstFcfs = fcfs.dispatchNext(250);
    assert(firstFcfs.has_value() && firstFcfs->requestId == r1);

    // Priority scheduling picks higher priority first, then ages older low-priority request
    Dispatcher prio(SchedulingAlgorithm::PRIORITY, 500);
    assert(prio.submitHallRequest(2, Direction::UP, 1, &r1, 100) == ErrorCode::OK);
    assert(prio.submitHallRequest(8, Direction::DOWN, 5, &r2, 200) == ErrorCode::OK);
    assert(prio.submitHallRequest(6, Direction::UP, 3, &r3, 250) == ErrorCode::OK);

    // At t=300ms: r1 eff=1+0=1, r2 eff=5+0=5, r3 eff=3+0=3 -> r2 wins
    const auto step1 = prio.dispatchNext(300);
    assert(step1.has_value() && step1->requestId == r2);

    // At t=2200ms: r1 waited 2100ms -> eff = 1 + (2100/500) = 5; r3 waited 1950ms -> eff = 3 + 3 = 6 -> r3 wins
    const auto step2 = prio.dispatchNext(2200);
    assert(step2.has_value() && step2->requestId == r3);

    // At t=2300ms: r1 is served without starvation
    const auto step3 = prio.dispatchNext(2300);
    assert(step3.has_value() && step3->requestId == r1);

    std::cout << "[PASS] testFcfsAndPriorityWithAging\n";
}

static void testElevatorScoringAndEligibility()
{
    Dispatcher dispatcher(SchedulingAlgorithm::PRIORITY, 1000);

    std::array<ElevatorSnapshot, 3> snaps{};
    snaps[0].elevatorId = 'A';
    snaps[0].currentFloor = 1;
    snaps[0].available = true;
    snaps[0].occupancy = 8;
    snaps[0].maxCapacity = 8; // Full capacity -> ineligible

    snaps[1].elevatorId = 'B';
    snaps[1].currentFloor = 8;
    snaps[1].available = true;
    snaps[1].occupancy = 2;
    snaps[1].maxCapacity = 8; // Under maintenance -> ineligible

    snaps[2].elevatorId = 'C';
    snaps[2].currentFloor = 6;
    snaps[2].available = true;
    snaps[2].occupancy = 1;
    snaps[2].maxCapacity = 8; // Eligible

    dispatcher.updateAllTelemetry(snaps);
    assert(dispatcher.setMaintenanceRestriction('B', true) == ErrorCode::OK);

    uint64_t reqId = 0;
    assert(dispatcher.submitHallRequest(7, Direction::DOWN, 3, &reqId, 500) == ErrorCode::OK);
    const auto assigned = dispatcher.dispatchNext(550);
    assert(assigned.has_value());
    assert(assigned->assignedElevator == 'C');

    // Emergency recall suspends new requests and blocks dispatching
    dispatcher.setEmergencyRecallActive(true);
    assert(dispatcher.submitHallRequest(4, Direction::UP, 2, nullptr, 600) == ErrorCode::ELEVATOR_UNAVAILABLE);
    assert(!dispatcher.dispatchNext(650).has_value());

    // Clearing recall restores passenger intake and dispatch service.
    dispatcher.setEmergencyRecallActive(false);
    assert(dispatcher.submitHallRequest(5, Direction::UP, 2, nullptr, 700) == ErrorCode::OK);
    assert(dispatcher.dispatchNext(750).has_value());

    std::cout << "[PASS] testElevatorScoringAndEligibility\n";
}

static void testWaitingRequestSemaphore()
{
    Dispatcher dispatcher(SchedulingAlgorithm::FCFS);

    // Initially, no requests are waiting.
    assert(dispatcher.waitingRequestSemaphoreValue() == 0);

    // Invalid requests must not increase the semaphore count.
    assert(dispatcher.submitHallRequest(
               0, Direction::UP, 1) == ErrorCode::INVALID_FLOOR);

    assert(dispatcher.waitingRequestSemaphoreValue() == 0);

    // Two valid requests should produce two semaphore tokens.
    assert(dispatcher.submitHallRequest(
               2, Direction::UP, 1, nullptr, 100) == ErrorCode::OK);

    assert(dispatcher.submitHallRequest(
               8, Direction::DOWN, 1, nullptr, 200) == ErrorCode::OK);

    assert(dispatcher.waitingRequestSemaphoreValue() == 2);

    // Assigning one request should consume one token.
    const auto assigned = dispatcher.dispatchNext(300);

    assert(assigned.has_value());
    assert(dispatcher.waitingRequestSemaphoreValue() == 1);

    // Emergency recall clears the remaining pending request.
    dispatcher.setEmergencyRecallActive(true);

    assert(dispatcher.waitingRequestSemaphoreValue() == 0);

    std::cout << "[PASS] testWaitingRequestSemaphore\n";
}

int main()
{
    testHallButtonValidation();
    testFcfsAndPriorityWithAging();
    testElevatorScoringAndEligibility();
    testWaitingRequestSemaphore();

    std::cout << "\nAll Phase 4 Dispatcher tests passed!\n";
    return 0;
}
