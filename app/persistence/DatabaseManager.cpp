#include "persistence/DatabaseManager.h"

#include <chrono>
#include <filesystem>

namespace elevator::persistence {

namespace {

class PreparedStatement {
public:
    PreparedStatement(sqlite3* db, const char* sql) noexcept : stmt_(nullptr) {
        if (db != nullptr) {
            sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr);
        }
    }

    ~PreparedStatement() {
        if (stmt_ != nullptr) {
            sqlite3_finalize(stmt_);
        }
    }

    PreparedStatement(const PreparedStatement&) = delete;
    PreparedStatement& operator=(const PreparedStatement&) = delete;

    bool valid() const noexcept { return stmt_ != nullptr; }
    sqlite3_stmt* get() const noexcept { return stmt_; }

private:
    sqlite3_stmt* stmt_;
};

void bindTextStatic(sqlite3_stmt* stmt, int index, const std::string& value) noexcept {
    sqlite3_bind_text(stmt, index, value.c_str(), static_cast<int>(value.size()), nullptr);
}

const char* moduleToString(ModuleId module) noexcept {
    switch (module) {
        case ModuleId::SUPERVISOR:         return "SUPERVISOR";
        case ModuleId::CAR_CONTROLLER:     return "CAR_CONTROLLER";
        case ModuleId::DISPATCHER:         return "DISPATCHER";
        case ModuleId::ENERGY_MAINTENANCE: return "ENERGY_MAINTENANCE";
        case ModuleId::GUI:                return "GUI";
    }
    return "UNKNOWN";
}

const char* algorithmToString(SchedulingAlgorithm algo) noexcept {
    switch (algo) {
        case SchedulingAlgorithm::SCAN:     return "SCAN";
        case SchedulingAlgorithm::LOOK:     return "LOOK";
        case SchedulingAlgorithm::FCFS:     return "FCFS";
        case SchedulingAlgorithm::PRIORITY: return "PRIORITY";
    }
    return "UNKNOWN";
}

Direction parseDirection(const std::string& text) noexcept {
    if (text == "UP") return Direction::UP;
    if (text == "DOWN") return Direction::DOWN;
    return Direction::NONE;
}

DoorStatus parseDoorStatus(const std::string& text) noexcept {
    if (text == "OPENING") return DoorStatus::OPENING;
    if (text == "OPEN") return DoorStatus::OPEN;
    if (text == "CLOSING") return DoorStatus::CLOSING;
    return DoorStatus::CLOSED;
}

ElevatorOperationalState parseOperationalState(const std::string& text) noexcept {
    if (text == "MOVING_UP") return ElevatorOperationalState::MOVING_UP;
    if (text == "MOVING_DOWN") return ElevatorOperationalState::MOVING_DOWN;
    if (text == "DOOR_OPENING") return ElevatorOperationalState::DOOR_OPENING;
    if (text == "DOOR_OPEN") return ElevatorOperationalState::DOOR_OPEN;
    if (text == "DOOR_CLOSING") return ElevatorOperationalState::DOOR_CLOSING;
    if (text == "WAITING") return ElevatorOperationalState::WAITING;
    if (text == "OUT_OF_SERVICE") return ElevatorOperationalState::OUT_OF_SERVICE;
    if (text == "EMERGENCY_RECALL") return ElevatorOperationalState::EMERGENCY_RECALL;
    return ElevatorOperationalState::IDLE;
}

std::string columnText(sqlite3_stmt* stmt, int col) {
    const unsigned char* raw = sqlite3_column_text(stmt, col);
    return raw ? std::string(reinterpret_cast<const char*>(raw)) : std::string{};
}

}  // namespace

DatabaseManager::DatabaseManager(std::string dbPath)
    : dbPath_(std::move(dbPath)), db_(nullptr) {}

DatabaseManager::~DatabaseManager() {
    close();
}

uint64_t DatabaseManager::currentEpochMs() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

bool DatabaseManager::isOpen() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return db_ != nullptr;
}

void DatabaseManager::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_ != nullptr) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool DatabaseManager::executeSql(const char* sql) {
    if (db_ == nullptr) {
        return false;
    }
    char* errMsg = nullptr;
    const int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &errMsg);
    if (errMsg != nullptr) {
        sqlite3_free(errMsg);
    }
    return rc == SQLITE_OK;
}

bool DatabaseManager::openAndInitialize() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_ != nullptr) {
        return true;
    }

    if (dbPath_ != ":memory:") {
        std::error_code ec;
        const std::filesystem::path p(dbPath_);
        if (p.has_parent_path() && !p.parent_path().empty()) {
            std::filesystem::create_directories(p.parent_path(), ec);
        }
    }

    if (sqlite3_open(dbPath_.c_str(), &db_) != SQLITE_OK) {
        if (db_ != nullptr) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return false;
    }

    sqlite3_busy_timeout(db_, 3000);
    executeSql("PRAGMA journal_mode=WAL;");
    executeSql("PRAGMA synchronous=NORMAL;");
    executeSql("PRAGMA foreign_keys=ON;");

    const char* schemaSql = R"SQL(
        CREATE TABLE IF NOT EXISTS elevator_telemetry (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            elevator_id TEXT NOT NULL,
            current_floor INTEGER NOT NULL,
            direction TEXT NOT NULL,
            state TEXT NOT NULL,
            door_status TEXT NOT NULL,
            occupancy INTEGER NOT NULL,
            max_capacity INTEGER NOT NULL,
            available INTEGER NOT NULL,
            total_distance INTEGER NOT NULL,
            completed_trips INTEGER NOT NULL,
            recorded_at_ms INTEGER NOT NULL
        );
        CREATE INDEX IF NOT EXISTS idx_telemetry_car_id
            ON elevator_telemetry(elevator_id, id DESC);

        CREATE TABLE IF NOT EXISTS hall_requests (
            request_id INTEGER PRIMARY KEY,
            floor INTEGER NOT NULL,
            direction TEXT NOT NULL,
            priority INTEGER NOT NULL,
            assigned_elevator TEXT NOT NULL,
            request_ts_ms INTEGER NOT NULL,
            assignment_ts_ms INTEGER NOT NULL,
            completed INTEGER NOT NULL
        );
        CREATE INDEX IF NOT EXISTS idx_hall_completed
            ON hall_requests(completed, request_id);

        CREATE TABLE IF NOT EXISTS cabin_requests (
            request_id INTEGER PRIMARY KEY,
            elevator_id TEXT NOT NULL,
            destination_floor INTEGER NOT NULL,
            request_ts_ms INTEGER NOT NULL,
            completed INTEGER NOT NULL
        );

        CREATE TABLE IF NOT EXISTS energy_logs (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            elevator_id TEXT NOT NULL,
            total_energy_kwh REAL NOT NULL,
            moving_energy_kwh REAL NOT NULL,
            idle_energy_kwh REAL NOT NULL,
            door_energy_kwh REAL NOT NULL,
            floors_travelled INTEGER NOT NULL,
            completed_trips INTEGER NOT NULL,
            energy_per_trip_kwh REAL NOT NULL,
            energy_per_floor_kwh REAL NOT NULL,
            recorded_at_ms INTEGER NOT NULL
        );

        CREATE TABLE IF NOT EXISTS maintenance_logs (
            maintenance_id INTEGER PRIMARY KEY,
            elevator_id TEXT NOT NULL,
            fault_type TEXT NOT NULL,
            severity INTEGER NOT NULL,
            restricts_elevator INTEGER NOT NULL,
            resolved INTEGER NOT NULL,
            technician TEXT NOT NULL,
            description TEXT NOT NULL,
            created_at_ms INTEGER NOT NULL,
            completed_at_ms INTEGER NOT NULL
        );

        CREATE TABLE IF NOT EXISTS algorithm_metrics (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            algorithm_name TEXT NOT NULL,
            total_requests INTEGER NOT NULL,
            completed_requests INTEGER NOT NULL,
            avg_wait_ms REAL NOT NULL,
            max_wait_ms INTEGER NOT NULL,
            total_distance_floors INTEGER NOT NULL,
            recorded_at_ms INTEGER NOT NULL
        );

        CREATE TABLE IF NOT EXISTS system_events (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            module_name TEXT NOT NULL,
            event_type TEXT NOT NULL,
            severity TEXT NOT NULL,
            details TEXT NOT NULL,
            recorded_at_ms INTEGER NOT NULL
        );
    )SQL";

    if (!executeSql(schemaSql)) {
        sqlite3_close(db_);
        db_ = nullptr;
        return false;
    }

    return true;
}

bool DatabaseManager::logElevatorTelemetry(const ElevatorSnapshot& snapshot,
                                           uint64_t timestampMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_ == nullptr) {
        return false;
    }

    const char* sql = R"SQL(
        INSERT INTO elevator_telemetry (
            elevator_id, current_floor, direction, state, door_status,
            occupancy, max_capacity, available, total_distance, completed_trips, recorded_at_ms
        ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11);
    )SQL";

    PreparedStatement stmt(db_, sql);
    if (!stmt.valid()) {
        return false;
    }

    const std::string carStr(1, snapshot.elevatorId);
    const std::string dirStr = toString(snapshot.currentDirection);
    const std::string stateStr = toString(snapshot.state);
    const std::string doorStr = toString(snapshot.doorStatus);
    const uint64_t ts = (timestampMs > 0) ? timestampMs : currentEpochMs();

    bindTextStatic(stmt.get(), 1, carStr);
    sqlite3_bind_int(stmt.get(), 2, snapshot.currentFloor);
    bindTextStatic(stmt.get(), 3, dirStr);
    bindTextStatic(stmt.get(), 4, stateStr);
    bindTextStatic(stmt.get(), 5, doorStr);
    sqlite3_bind_int(stmt.get(), 6, snapshot.occupancy);
    sqlite3_bind_int(stmt.get(), 7, snapshot.maxCapacity);
    sqlite3_bind_int(stmt.get(), 8, snapshot.available ? 1 : 0);
    sqlite3_bind_int64(stmt.get(), 9, static_cast<sqlite3_int64>(snapshot.totalDistanceTravelled));
    sqlite3_bind_int64(stmt.get(), 10, static_cast<sqlite3_int64>(snapshot.completedTrips));
    sqlite3_bind_int64(stmt.get(), 11, static_cast<sqlite3_int64>(ts));

    return sqlite3_step(stmt.get()) == SQLITE_DONE;
}

bool DatabaseManager::logAllElevatorTelemetry(
    const std::array<ElevatorSnapshot, config::kElevatorCount>& snapshots,
    uint64_t timestampMs) {
    const uint64_t ts = (timestampMs > 0) ? timestampMs : currentEpochMs();
    for (const auto& snap : snapshots) {
        if (!logElevatorTelemetry(snap, ts)) {
            return false;
        }
    }
    return true;
}

bool DatabaseManager::upsertHallRequest(const HallRequest& request) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_ == nullptr) {
        return false;
    }

    const char* sql = R"SQL(
        INSERT INTO hall_requests (
            request_id, floor, direction, priority, assigned_elevator,
            request_ts_ms, assignment_ts_ms, completed
        ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8)
        ON CONFLICT(request_id) DO UPDATE SET
            assigned_elevator = excluded.assigned_elevator,
            assignment_ts_ms = excluded.assignment_ts_ms,
            completed = excluded.completed;
    )SQL";

    PreparedStatement stmt(db_, sql);
    if (!stmt.valid()) {
        return false;
    }

    const std::string dirStr = toString(request.direction);
    const std::string carStr =
        (request.assignedElevator != '\0') ? std::string(1, request.assignedElevator) : std::string{};

    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(request.requestId));
    sqlite3_bind_int(stmt.get(), 2, request.floor);
    bindTextStatic(stmt.get(), 3, dirStr);
    sqlite3_bind_int(stmt.get(), 4, request.priority);
    bindTextStatic(stmt.get(), 5, carStr);
    sqlite3_bind_int64(stmt.get(), 6, static_cast<sqlite3_int64>(request.requestTimestampMs));
    sqlite3_bind_int64(stmt.get(), 7, static_cast<sqlite3_int64>(request.assignmentTimestampMs));
    sqlite3_bind_int(stmt.get(), 8, request.completed ? 1 : 0);

    return sqlite3_step(stmt.get()) == SQLITE_DONE;
}

bool DatabaseManager::upsertCabinRequest(const CabinRequest& request) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_ == nullptr) {
        return false;
    }

    const char* sql = R"SQL(
        INSERT INTO cabin_requests (
            request_id, elevator_id, destination_floor, request_ts_ms, completed
        ) VALUES (?1, ?2, ?3, ?4, ?5)
        ON CONFLICT(request_id) DO UPDATE SET
            completed = excluded.completed;
    )SQL";

    PreparedStatement stmt(db_, sql);
    if (!stmt.valid()) {
        return false;
    }

    const std::string carStr(1, request.elevatorId);
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(request.requestId));
    bindTextStatic(stmt.get(), 2, carStr);
    sqlite3_bind_int(stmt.get(), 3, request.destinationFloor);
    sqlite3_bind_int64(stmt.get(), 4, static_cast<sqlite3_int64>(request.requestTimestampMs));
    sqlite3_bind_int(stmt.get(), 5, request.completed ? 1 : 0);

    return sqlite3_step(stmt.get()) == SQLITE_DONE;
}

bool DatabaseManager::logEnergyMetrics(const energy_maintenance::ElevatorEnergyMetrics& metrics,
                                       uint64_t timestampMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_ == nullptr) {
        return false;
    }

    const char* sql = R"SQL(
        INSERT INTO energy_logs (
            elevator_id, total_energy_kwh, moving_energy_kwh, idle_energy_kwh, door_energy_kwh,
            floors_travelled, completed_trips, energy_per_trip_kwh, energy_per_floor_kwh, recorded_at_ms
        ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10);
    )SQL";

    PreparedStatement stmt(db_, sql);
    if (!stmt.valid()) {
        return false;
    }

    const std::string carStr(1, metrics.elevatorId);
    const uint64_t ts = (timestampMs > 0) ? timestampMs : currentEpochMs();

    bindTextStatic(stmt.get(), 1, carStr);
    sqlite3_bind_double(stmt.get(), 2, metrics.totalEstimatedEnergyKwh);
    sqlite3_bind_double(stmt.get(), 3, metrics.movingEnergyKwh);
    sqlite3_bind_double(stmt.get(), 4, metrics.idleEnergyKwh);
    sqlite3_bind_double(stmt.get(), 5, metrics.doorEnergyKwh);
    sqlite3_bind_int64(stmt.get(), 6, static_cast<sqlite3_int64>(metrics.floorsTravelled));
    sqlite3_bind_int64(stmt.get(), 7, static_cast<sqlite3_int64>(metrics.completedTrips));
    sqlite3_bind_double(stmt.get(), 8, metrics.energyPerTripKwh());
    sqlite3_bind_double(stmt.get(), 9, metrics.energyPerFloorKwh());
    sqlite3_bind_int64(stmt.get(), 10, static_cast<sqlite3_int64>(ts));

    return sqlite3_step(stmt.get()) == SQLITE_DONE;
}

bool DatabaseManager::logAllEnergyMetrics(
    const std::array<energy_maintenance::ElevatorEnergyMetrics, config::kElevatorCount>& allMetrics,
    uint64_t timestampMs) {
    const uint64_t ts = (timestampMs > 0) ? timestampMs : currentEpochMs();
    for (const auto& m : allMetrics) {
        if (!logEnergyMetrics(m, ts)) {
            return false;
        }
    }
    return true;
}

bool DatabaseManager::upsertMaintenanceRecord(
    const energy_maintenance::MaintenanceRecord& record) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_ == nullptr) {
        return false;
    }

    const char* sql = R"SQL(
        INSERT INTO maintenance_logs (
            maintenance_id, elevator_id, fault_type, severity, restricts_elevator,
            resolved, technician, description, created_at_ms, completed_at_ms
        ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10)
        ON CONFLICT(maintenance_id) DO UPDATE SET
            resolved = excluded.resolved,
            completed_at_ms = excluded.completed_at_ms;
    )SQL";

    PreparedStatement stmt(db_, sql);
    if (!stmt.valid()) {
        return false;
    }

    const std::string carStr(1, record.elevatorId);
    const std::string faultStr = energy_maintenance::toString(record.faultType);

    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(record.maintenanceId));
    bindTextStatic(stmt.get(), 2, carStr);
    bindTextStatic(stmt.get(), 3, faultStr);
    sqlite3_bind_int(stmt.get(), 4, record.severity);
    sqlite3_bind_int(stmt.get(), 5, record.restrictsElevator ? 1 : 0);
    sqlite3_bind_int(stmt.get(), 6, record.resolved ? 1 : 0);
    bindTextStatic(stmt.get(), 7, record.technicianAssigned);
    bindTextStatic(stmt.get(), 8, record.description);
    sqlite3_bind_int64(stmt.get(), 9, static_cast<sqlite3_int64>(record.createdAtMs));
    sqlite3_bind_int64(stmt.get(), 10, static_cast<sqlite3_int64>(record.completedAtMs));

    return sqlite3_step(stmt.get()) == SQLITE_DONE;
}

bool DatabaseManager::logAlgorithmMetrics(const dispatcher::DispatcherStats& stats,
                                          uint64_t totalDistanceFloors,
                                          uint64_t timestampMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_ == nullptr) {
        return false;
    }

    const char* sql = R"SQL(
        INSERT INTO algorithm_metrics (
            algorithm_name, total_requests, completed_requests, avg_wait_ms,
            max_wait_ms, total_distance_floors, recorded_at_ms
        ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7);
    )SQL";

    PreparedStatement stmt(db_, sql);
    if (!stmt.valid()) {
        return false;
    }

    const std::string algoStr = algorithmToString(stats.activeAlgorithm);
    const uint64_t ts = (timestampMs > 0) ? timestampMs : currentEpochMs();

    bindTextStatic(stmt.get(), 1, algoStr);
    sqlite3_bind_int64(stmt.get(), 2, static_cast<sqlite3_int64>(stats.totalReceived));
    sqlite3_bind_int64(stmt.get(), 3, static_cast<sqlite3_int64>(stats.completedCount));
    sqlite3_bind_double(stmt.get(), 4, stats.averageWaitingTimeMs);
    sqlite3_bind_int64(stmt.get(), 5, static_cast<sqlite3_int64>(stats.maxWaitingTimeMs));
    sqlite3_bind_int64(stmt.get(), 6, static_cast<sqlite3_int64>(totalDistanceFloors));
    sqlite3_bind_int64(stmt.get(), 7, static_cast<sqlite3_int64>(ts));

    return sqlite3_step(stmt.get()) == SQLITE_DONE;
}

bool DatabaseManager::logSystemEvent(ModuleId module,
                                     const std::string& eventType,
                                     const std::string& severity,
                                     const std::string& details,
                                     uint64_t timestampMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_ == nullptr) {
        return false;
    }

    const char* sql = R"SQL(
        INSERT INTO system_events (
            module_name, event_type, severity, details, recorded_at_ms
        ) VALUES (?1, ?2, ?3, ?4, ?5);
    )SQL";

    PreparedStatement stmt(db_, sql);
    if (!stmt.valid()) {
        return false;
    }

    const std::string modStr = moduleToString(module);
    const uint64_t ts = (timestampMs > 0) ? timestampMs : currentEpochMs();

    bindTextStatic(stmt.get(), 1, modStr);
    bindTextStatic(stmt.get(), 2, eventType);
    bindTextStatic(stmt.get(), 3, severity);
    bindTextStatic(stmt.get(), 4, details);
    sqlite3_bind_int64(stmt.get(), 5, static_cast<sqlite3_int64>(ts));

    return sqlite3_step(stmt.get()) == SQLITE_DONE;
}

RecoveryState DatabaseManager::recoverSystemState() {
    std::lock_guard<std::mutex> lock(mutex_);
    RecoveryState state{};
    for (std::size_t i = 0; i < config::kElevatorCount; ++i) {
        state.elevatorSnapshots[i].elevatorId = config::kElevatorIds[i];
        state.elevatorSnapshots[i].currentFloor = config::kMinFloor;
    }
    if (db_ == nullptr) {
        return state;
    }

    const char* telemSql = R"SQL(
        SELECT current_floor, direction, state, door_status, occupancy,
               max_capacity, available, total_distance, completed_trips
        FROM elevator_telemetry
        WHERE elevator_id = ?1
        ORDER BY id DESC
        LIMIT 1;
    )SQL";

    for (std::size_t i = 0; i < config::kElevatorCount; ++i) {
        PreparedStatement stmt(db_, telemSql);
        if (!stmt.valid()) {
            continue;
        }
        const std::string carStr(1, config::kElevatorIds[i]);
        bindTextStatic(stmt.get(), 1, carStr);
        if (sqlite3_step(stmt.get()) == SQLITE_ROW) {
            auto& snap = state.elevatorSnapshots[i];
            snap.currentFloor = sqlite3_column_int(stmt.get(), 0);
            snap.currentDirection = parseDirection(columnText(stmt.get(), 1));
            snap.state = parseOperationalState(columnText(stmt.get(), 2));
            snap.doorStatus = parseDoorStatus(columnText(stmt.get(), 3));
            snap.occupancy = sqlite3_column_int(stmt.get(), 4);
            snap.maxCapacity = sqlite3_column_int(stmt.get(), 5);
            snap.available = (sqlite3_column_int(stmt.get(), 6) != 0);
            snap.totalDistanceTravelled =
                static_cast<uint64_t>(sqlite3_column_int64(stmt.get(), 7));
            snap.completedTrips =
                static_cast<uint64_t>(sqlite3_column_int64(stmt.get(), 8));
            state.recoveredElevatorCount += 1;
        }
    }

    const char* hallSql = R"SQL(
        SELECT request_id, floor, direction, priority, assigned_elevator,
               request_ts_ms, assignment_ts_ms, completed
        FROM hall_requests
        WHERE completed = 0
        ORDER BY request_id ASC;
    )SQL";

    PreparedStatement hallStmt(db_, hallSql);
    if (hallStmt.valid()) {
        while (sqlite3_step(hallStmt.get()) == SQLITE_ROW) {
            HallRequest req{};
            req.requestId = static_cast<uint64_t>(sqlite3_column_int64(hallStmt.get(), 0));
            req.floor = sqlite3_column_int(hallStmt.get(), 1);
            req.direction = parseDirection(columnText(hallStmt.get(), 2));
            req.priority = sqlite3_column_int(hallStmt.get(), 3);
            const std::string assignedStr = columnText(hallStmt.get(), 4);
            req.assignedElevator = assignedStr.empty() ? '\0' : assignedStr[0];
            req.requestTimestampMs =
                static_cast<uint64_t>(sqlite3_column_int64(hallStmt.get(), 5));
            req.assignmentTimestampMs =
                static_cast<uint64_t>(sqlite3_column_int64(hallStmt.get(), 6));
            req.completed = (sqlite3_column_int(hallStmt.get(), 7) != 0);
            state.unfinishedHallRequests.push_back(req);
        }
    }

    const char* faultCountSql = "SELECT COUNT(*) FROM maintenance_logs WHERE resolved = 0;";
    PreparedStatement faultStmt(db_, faultCountSql);
    if (faultStmt.valid() && sqlite3_step(faultStmt.get()) == SQLITE_ROW) {
        state.unresolvedFaultCount =
            static_cast<std::size_t>(sqlite3_column_int64(faultStmt.get(), 0));
    }

    return state;
}

uint64_t DatabaseManager::queryCountLocked(const char* tableName) const {
    if (db_ == nullptr) {
        return 0;
    }
    const std::string sql = std::string("SELECT COUNT(*) FROM ") + tableName + ";";
    PreparedStatement stmt(db_, sql.c_str());
    if (!stmt.valid()) {
        return 0;
    }
    if (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        return static_cast<uint64_t>(sqlite3_column_int64(stmt.get(), 0));
    }
    return 0;
}

TableRowCounts DatabaseManager::getTableRowCounts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    TableRowCounts counts{};
    counts.elevatorTelemetry = queryCountLocked("elevator_telemetry");
    counts.hallRequests = queryCountLocked("hall_requests");
    counts.cabinRequests = queryCountLocked("cabin_requests");
    counts.energyLogs = queryCountLocked("energy_logs");
    counts.maintenanceLogs = queryCountLocked("maintenance_logs");
    counts.algorithmMetrics = queryCountLocked("algorithm_metrics");
    counts.systemEvents = queryCountLocked("system_events");
    return counts;
}

std::vector<SystemEventRecord> DatabaseManager::getRecentSystemEvents(std::size_t limit) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<SystemEventRecord> events;
    if (db_ == nullptr) {
        return events;
    }

    const char* sql = R"SQL(
        SELECT id, module_name, event_type, severity, details, recorded_at_ms
        FROM system_events
        ORDER BY id DESC
        LIMIT ?1;
    )SQL";

    PreparedStatement stmt(db_, sql);
    if (!stmt.valid()) {
        return events;
    }
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(limit));

    while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        SystemEventRecord rec{};
        rec.id = static_cast<uint64_t>(sqlite3_column_int64(stmt.get(), 0));
        rec.moduleName = columnText(stmt.get(), 1);
        rec.eventType = columnText(stmt.get(), 2);
        rec.severity = columnText(stmt.get(), 3);
        rec.details = columnText(stmt.get(), 4);
        rec.recordedAtMs = static_cast<uint64_t>(sqlite3_column_int64(stmt.get(), 5));
        events.push_back(std::move(rec));
    }
    return events;
}

}  // namespace elevator::persistence
