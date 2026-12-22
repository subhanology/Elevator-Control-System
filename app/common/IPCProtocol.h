#pragma once

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <type_traits>

#include "common/Types.h"

namespace elevator::ipc
{

    inline constexpr uint32_t kProtocolMagic = 0x454C4556; // "ELEV"
    inline constexpr uint16_t kProtocolVersion = 2;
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

        ENERGY_MAINTENANCE_UPDATE = 17,
        REPORT_MAINTENANCE_FAULT = 18,
        RESOLVE_MAINTENANCE_FAULT = 19,
        RUN_BANKER_CHECK = 20,
        RUN_DEADLOCK_CHECK = 21,
        CABIN_DESTINATION = 22,
        BOARD_PASSENGER = 23,
        ALIGHT_PASSENGER = 24,
        SET_CAR_ALGORITHM = 25,
        CAR_EMERGENCY_STOP = 26,
        CAR_COMMAND_RESULT = 27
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
        uint8_t activeCarAlgorithm = static_cast<uint8_t>(SchedulingAlgorithm::LOOK);
        int32_t workerPid = 0;
        uint64_t movementStack = 0;
        uint64_t doorStack = 0;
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
        uint32_t tripsCompleted = 0;
        int32_t currentFloor = 1;
        uint8_t emergencyRecallActive = 0;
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

    struct CarCommandResultPayload {
        char elevatorId = 'A';
        MessageType command = MessageType::HEARTBEAT;
        ErrorCode result = ErrorCode::OK;
        uint64_t requestId = 0;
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
        uint64_t requestTimestampMs = 0;
        uint64_t assignmentTimestampMs = 0;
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

    inline constexpr std::size_t kMaxMaintenanceRecords = 8;

    struct MaintenanceEnergyItem
    {
        char elevatorId = 'A';
        double totalKwh = 0.0;
        double movingKwh = 0.0;
        double idleKwh = 0.0;
        double doorKwh = 0.0;
        uint64_t floorsTravelled = 0;
        uint64_t completedTrips = 0;
        uint64_t operatingCycles = 0;
    };

    struct MaintenanceFaultItem
    {
        uint64_t maintenanceId = 0;
        char elevatorId = 'A';
        FaultType faultType = FaultType::NONE;
        int32_t severity = 0;
        uint8_t resolved = 0;
        uint8_t restrictsElevator = 0;
        uint64_t createdAtMs = 0;
        uint64_t completedAtMs = 0;
        char description[96]{};
        char technician[32]{};
    };

    struct EnergyMaintenanceUpdatePayload
    {
        MaintenanceEnergyItem energy[3]{};

        uint32_t activeFaultCount = 0;
        uint32_t historyCount = 0;
        MaintenanceFaultItem records[kMaxMaintenanceRecords]{};

        int32_t totalTechnicians = 3;
        int32_t availableTechnicians = 3;
        int32_t totalServiceBays = 3;
        int32_t availableServiceBays = 3;
        int32_t totalSpareParts = 2;
        int32_t availableSpareParts = 2;

        uint8_t bankerSafe = 0;
        uint8_t bankerResultAvailable = 0;
        uint8_t deadlockDetected = 0;
        uint8_t deadlockResultAvailable = 0;

        uint32_t deadlockedTaskCount = 0;
        uint64_t bankerTimeNs = 0;
        uint64_t deadlockTimeNs = 0;
    };

    struct MaintenanceFaultCommandPayload
    {
        char elevatorId = 'A';
        FaultType faultType = FaultType::NONE;
        uint64_t maintenanceId = 0;
    };

    struct MaintenanceCommandPayload
    {
        uint8_t reserved = 0;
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
        CarCommandResultPayload carCommandResult;
        ProcessReadyPayload processReady;
        StatusReportPayload statusReport;
        SetDispatchAlgorithmPayload setDispatchAlgorithm;
        DispatcherRequestUpdatePayload dispatcherRequestUpdate;
        DispatcherStatsUpdatePayload dispatcherStatsUpdate;

        EnergyMaintenanceUpdatePayload energyMaintenanceUpdate;
        MaintenanceFaultCommandPayload maintenanceFaultCommand;
        MaintenanceCommandPayload maintenanceCommand;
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
