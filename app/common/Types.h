#pragma once

#include <cstdint>

namespace elevator {

enum class ModuleId : uint8_t {
    SUPERVISOR = 0,
    CAR_CONTROLLER = 1,
    DISPATCHER = 2,
    ENERGY_MAINTENANCE = 3,
    GUI = 4
};

enum class Direction : int8_t {
    DOWN = -1,
    NONE = 0,
    UP = 1
};

enum class DoorStatus : uint8_t {
    CLOSED = 0,
    OPENING = 1,
    OPEN = 2,
    CLOSING = 3
};

enum class ElevatorOperationalState : uint8_t {
    IDLE = 0,
    MOVING_UP = 1,
    MOVING_DOWN = 2,
    DOOR_OPENING = 3,
    DOOR_OPEN = 4,
    DOOR_CLOSING = 5,
    WAITING = 6,
    OUT_OF_SERVICE = 7,
    EMERGENCY_RECALL = 8
};

enum class FaultType : uint8_t {
    NONE = 0,
    DOOR_MALFUNCTION = 1,
    MOTOR_MALFUNCTION = 2,
    SENSOR_MALFUNCTION = 3,
    MAINTENANCE_WARNING = 4
};

enum class SchedulingAlgorithm : uint8_t {
    SCAN = 0,
    LOOK = 1,
    FCFS = 2,
    PRIORITY = 3
};

enum class ErrorCode : uint8_t {
    OK = 0,
    INVALID_FLOOR = 1,
    INVALID_ELEVATOR = 2,
    CAPACITY_EXCEEDED = 3,
    ELEVATOR_UNAVAILABLE = 4,
    DOORS_NOT_CLOSED = 5,
    DUPLICATE_REQUEST = 6,
    INVALID_COUNT = 7,
    IPC_ERROR = 8,
    INVALID_DIRECTION = 9
};

struct HallRequest {
    uint64_t requestId = 0;
    int floor = 1;
    Direction direction = Direction::NONE;
    uint64_t requestTimestampMs = 0;
    int priority = 1;
    char assignedElevator = '\0';
    uint64_t assignmentTimestampMs = 0;
    bool completed = false;
    bool acknowledged = false;
};

struct CabinRequest {
    uint64_t requestId = 0;
    char elevatorId = '\0';
    int destinationFloor = 1;
    uint64_t requestTimestampMs = 0;
    bool completed = false;
};

inline const char* toString(Direction dir) {
    switch (dir) {
        case Direction::DOWN: return "DOWN";
        case Direction::NONE: return "NONE";
        case Direction::UP:   return "UP";
    }
    return "UNKNOWN";
}

inline const char* toString(DoorStatus status) {
    switch (status) {
        case DoorStatus::CLOSED:  return "CLOSED";
        case DoorStatus::OPENING: return "OPENING";
        case DoorStatus::OPEN:    return "OPEN";
        case DoorStatus::CLOSING: return "CLOSING";
    }
    return "UNKNOWN";
}

inline const char* toString(ElevatorOperationalState state) {
    switch (state) {
        case ElevatorOperationalState::IDLE:             return "IDLE";
        case ElevatorOperationalState::MOVING_UP:        return "MOVING_UP";
        case ElevatorOperationalState::MOVING_DOWN:      return "MOVING_DOWN";
        case ElevatorOperationalState::DOOR_OPENING:     return "DOOR_OPENING";
        case ElevatorOperationalState::DOOR_OPEN:        return "DOOR_OPEN";
        case ElevatorOperationalState::DOOR_CLOSING:     return "DOOR_CLOSING";
        case ElevatorOperationalState::WAITING:          return "WAITING";
        case ElevatorOperationalState::OUT_OF_SERVICE:   return "OUT_OF_SERVICE";
        case ElevatorOperationalState::EMERGENCY_RECALL: return "EMERGENCY_RECALL";
    }
    return "UNKNOWN";
}

inline const char* toString(ErrorCode err) {
    switch (err) {
        case ErrorCode::OK:                   return "OK";
        case ErrorCode::INVALID_FLOOR:        return "INVALID_FLOOR";
        case ErrorCode::INVALID_ELEVATOR:     return "INVALID_ELEVATOR";
        case ErrorCode::CAPACITY_EXCEEDED:    return "CAPACITY_EXCEEDED";
        case ErrorCode::ELEVATOR_UNAVAILABLE: return "ELEVATOR_UNAVAILABLE";
        case ErrorCode::DOORS_NOT_CLOSED:     return "DOORS_NOT_CLOSED";
        case ErrorCode::DUPLICATE_REQUEST:    return "DUPLICATE_REQUEST";
        case ErrorCode::INVALID_COUNT:        return "INVALID_COUNT";
        case ErrorCode::IPC_ERROR:            return "IPC_ERROR";
        case ErrorCode::INVALID_DIRECTION:    return "INVALID_DIRECTION";
    }
    return "UNKNOWN";
}

}  // namespace elevator
