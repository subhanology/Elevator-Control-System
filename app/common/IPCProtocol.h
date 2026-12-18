#pragma once

#include <cstdint>
#include <cstring>
#include <type_traits>

#include "common/Types.h"

namespace elevator::ipc
{

    inline constexpr uint32_t kProtocolMagic = 0x454C4556; // "ELEV"
    inline constexpr uint16_t kProtocolVersion = 1;
    inline constexpr std::size_t kMaxPipeAtomicBytes = 4096;

    enum class MessageType : uint16_t
    {
        HEARTBEAT = 1,
        HALL_REQUEST_ASSIGN = 2,
        ELEVATOR_TELEMETRY = 3,
        REQUEST_COMPLETED = 4,
        FAULT_ALERT = 5,
        AVAILABILITY_UPDATE = 6,
        ENERGY_EVENT = 7,
        EMERGENCY_RECALL = 8,
        SHUTDOWN_COMMAND = 9,
        HALL_REQUEST_SUBMIT = 10,
        PROCESS_READY = 11,
        STATUS_REPORT = 12,
        DISPATCH_CYCLE = 13,
        SET_DISPATCH_ALGORITHM = 14,
        DISPATCHER_REQUEST_UPDATE = 15,
        DISPATCHER_STATS_UPDATE = 16,
        CABIN_DESTINATION = 22,
        BOARD_PASSENGER = 23,
        ALIGHT_PASSENGER = 24
    };

#pragma pack(push, 1)
    struct IPCMessageHeader
    {
        uint32_t magic = kProtocolMagic;
        uint16_t version = kProtocolVersion;
        MessageType type = MessageType::HEARTBEAT;
        ModuleId sender = ModuleId::SUPERVISOR;
        ModuleId receiver = ModuleId::SUPERVISOR;
        uint64_t sequenceNumber = 0;
        uint64_t timestampMs = 0;
    };

    struct HallSubmitPayload
    {
        int32_t floor = 1;
        Direction direction = Direction::NONE;
        int32_t priority = 1;
    };

    struct HallAssignPayload
    {
        uint64_t requestId = 0;
        char elevatorId = '\0';
        int32_t pickupFloor = 1;
        Direction requestedDirection = Direction::NONE;
        int32_t priority = 1;
    };

    struct TelemetryPayload
    {
        char elevatorId = '\0';
        int32_t currentFloor = 1;
        Direction currentDirection = Direction::NONE;
        ElevatorOperationalState state = ElevatorOperationalState::IDLE;
        DoorStatus doorStatus = DoorStatus::CLOSED;
        int32_t occupancy = 0;
        int32_t maxCapacity = 8;
        uint8_t available = 1;
        uint64_t totalDistanceTravelled = 0;
        uint64_t completedTrips = 0;
        uint16_t pendingStopsMask = 0;
        int32_t nextTargetFloor = 0;
        uint8_t emergencyRecallActive = 0;
    };

    struct RequestCompletedPayload
    {
        uint64_t requestId = 0;
        char elevatorId = '\0';
        int32_t floor = 1;
        uint8_t isHallRequest = 0;
    };

    struct FaultAlertPayload
    {
        char elevatorId = '\0';
        FaultType faultType = FaultType::NONE;
        uint8_t restrictAssignments = 0;
        int32_t severity = 1;
    };

    struct EnergyEventPayload
    {
        char elevatorId = '\0';
        ElevatorOperationalState activityState = ElevatorOperationalState::IDLE;
        uint32_t durationMs = 0;
        uint32_t floorsMoved = 0;
    };

    struct EmergencyRecallPayload
    {
        uint8_t activate = 1;
        int32_t recallFloor = 1;
    };

    struct CarControlPayload
    {
        char elevatorId = 'A';
        int32_t floor = 1;
        int32_t passengerCount = 1;
    };

    struct ProcessReadyPayload
    {
        int32_t pid = 0;
        int32_t ppid = 0;
        ModuleId module = ModuleId::SUPERVISOR;
    };

    struct StatusReportPayload
    {
        int32_t pid = 0;
        uint64_t metricA = 0;
        uint64_t metricB = 0;
        uint8_t healthy = 1;
    };

    struct SetDispatchAlgorithmPayload
    {
        uint8_t algorithm = static_cast<uint8_t>(SchedulingAlgorithm::PRIORITY);
    };

    struct DispatcherRequestUpdatePayload
    {
        uint64_t requestId = 0;
        int32_t floor = 1;
        Direction direction = Direction::NONE;
        int32_t priority = 1;

        char assignedElevator = '\0';

        // 0 = Pending, 1 = Assigned, 2 = Completed
        uint8_t status = 0;

        uint64_t waitingTimeMs = 0;
    };

    struct DispatcherStatsUpdatePayload
    {
        uint8_t activeAlgorithm =
            static_cast<uint8_t>(SchedulingAlgorithm::PRIORITY);

        uint32_t totalReceived = 0;
        uint32_t pendingCount = 0;
        uint32_t assignedCount = 0;
        uint32_t completedCount = 0;

        uint64_t averageWaitingTimeMs = 0;
        uint64_t maxWaitingTimeMs = 0;
    };

    union IPCPayload
    {
        HallSubmitPayload hallSubmit;
        HallAssignPayload hallAssign;
        TelemetryPayload telemetry;
        RequestCompletedPayload requestCompleted;
        FaultAlertPayload faultAlert;
        EnergyEventPayload energyEvent;
        EmergencyRecallPayload emergencyRecall;
        CarControlPayload carControl;
        ProcessReadyPayload processReady;
        StatusReportPayload statusReport;
        SetDispatchAlgorithmPayload setDispatchAlgorithm;
        DispatcherRequestUpdatePayload dispatcherRequestUpdate;
        DispatcherStatsUpdatePayload dispatcherStatsUpdate;
    };

    struct IPCEnvelope
    {
        IPCMessageHeader header{};
        IPCPayload payload{};
    };
#pragma pack(pop)

    inline IPCEnvelope makeEnvelope(MessageType type,
                                    ModuleId sender,
                                    ModuleId receiver,
                                    uint64_t seq = 0,
                                    uint64_t timestampMs = 0) noexcept
    {
        IPCEnvelope env{};
        env.header.magic = kProtocolMagic;
        env.header.version = kProtocolVersion;
        env.header.type = type;
        env.header.sender = sender;
        env.header.receiver = receiver;
        env.header.sequenceNumber = seq;
        env.header.timestampMs = timestampMs;
        return env;
    }

    inline bool isValidEnvelope(const IPCEnvelope &env) noexcept
    {
        return env.header.magic == kProtocolMagic &&
               env.header.version == kProtocolVersion;
    }

    static_assert(std::is_trivially_copyable_v<IPCEnvelope>,
                  "IPCEnvelope must be trivially copyable for pipe/FIFO transport");
    static_assert(sizeof(IPCEnvelope) <= kMaxPipeAtomicBytes,
                  "IPCEnvelope must fit within POSIX PIPE_BUF atomic write limit");

} // namespace elevator::ipc
