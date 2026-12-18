#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <sqlite3.h>
#include <string>
#include <vector>

#include "common/Config.h"
#include "common/ElevatorState.h"
#include "common/Types.h"
#include "dispatcher/Dispatcher.h"
#include "energy_maintenance/EnergyMonitor.h"
#include "energy_maintenance/MaintenanceManager.h"

namespace elevator::persistence {

struct TableRowCounts {
    uint64_t elevatorTelemetry = 0;
    uint64_t hallRequests = 0;
    uint64_t cabinRequests = 0;
    uint64_t energyLogs = 0;
    uint64_t maintenanceLogs = 0;
    uint64_t algorithmMetrics = 0;
    uint64_t systemEvents = 0;
};

struct SystemEventRecord {
    uint64_t id = 0;
    std::string moduleName;
    std::string eventType;
    std::string severity;
    std::string details;
    uint64_t recordedAtMs = 0;
};

struct RecoveryState {
    std::size_t recoveredElevatorCount = 0;
    std::array<ElevatorSnapshot, config::kElevatorCount> elevatorSnapshots{};
    std::vector<HallRequest> unfinishedHallRequests;
    std::size_t unresolvedFaultCount = 0;
};

class DatabaseManager {
public:
    explicit DatabaseManager(std::string dbPath = "data/elevator_system.db");
    ~DatabaseManager();

    DatabaseManager(const DatabaseManager&) = delete;
    DatabaseManager& operator=(const DatabaseManager&) = delete;

    bool openAndInitialize();
    void close();
    bool isOpen() const noexcept;
    const std::string& dbPath() const noexcept { return dbPath_; }

    // Parameterized persistence operations across all 7 tables
    bool logElevatorTelemetry(const ElevatorSnapshot& snapshot, uint64_t timestampMs = 0);
    bool logAllElevatorTelemetry(
        const std::array<ElevatorSnapshot, config::kElevatorCount>& snapshots,
        uint64_t timestampMs = 0);

    bool upsertHallRequest(const HallRequest& request);
    bool upsertCabinRequest(const CabinRequest& request);

    bool logEnergyMetrics(const energy_maintenance::ElevatorEnergyMetrics& metrics,
                          uint64_t timestampMs = 0);
    bool logAllEnergyMetrics(
        const std::array<energy_maintenance::ElevatorEnergyMetrics, config::kElevatorCount>& allMetrics,
        uint64_t timestampMs = 0);

    bool upsertMaintenanceRecord(const energy_maintenance::MaintenanceRecord& record);

    bool logAlgorithmMetrics(const dispatcher::DispatcherStats& stats,
                             uint64_t totalDistanceFloors,
                             uint64_t timestampMs = 0);

    bool logSystemEvent(ModuleId module,
                        const std::string& eventType,
                        const std::string& severity,
                        const std::string& details,
                        uint64_t timestampMs = 0);

    // Startup recovery & audit queries
    RecoveryState recoverSystemState();
    TableRowCounts getTableRowCounts() const;
    std::vector<SystemEventRecord> getRecentSystemEvents(std::size_t limit = 10) const;

private:
    static uint64_t currentEpochMs();
    bool executeSql(const char* sql);
    uint64_t queryCountLocked(const char* tableName) const;

    std::string dbPath_;
    mutable std::mutex mutex_;
    sqlite3* db_;
};

}  // namespace elevator::persistence
