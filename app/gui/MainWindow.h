#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QHash>
#include <array>
#include <cstdint>
#include <string>
#include "processes/Supervisor.h"
#include "common/IPCProtocol.h"
#include "car_controller/CarController.h"
#include "gui/CarControllerPanel.h"
#include "common/Config.h"
#include "common/ElevatorState.h"
#include "common/Types.h"
#include "dispatcher/Dispatcher.h"
#include "energy_maintenance/EnergyMonitor.h"
#include "energy_maintenance/MaintenanceManager.h"
#include "gui/ElevatorShaftWidget.h"
#include "persistence/DatabaseManager.h"

namespace elevator::gui
{

    class MainWindow : public QMainWindow
    {
        Q_OBJECT

    public:
        explicit MainWindow(const std::string &dbPath = "data/elevator_system.db",
                            QWidget *parent = nullptr);
        ~MainWindow() override;

        // Public programmatic triggers for automated integration verification
        void triggerHallCall(int floor, Direction direction, int priority);
        void triggerCabinDestination(char elevatorId, int floor);
        void triggerFaultSimulation(char elevatorId, FaultType faultType);
        void triggerResolveLatestFault();
        void triggerEmergencyRecall(bool activate);
        void stepSimulationTick();

        dispatcher::DispatcherStats currentDispatcherStats() const;
        persistence::TableRowCounts currentDatabaseCounts() const;

        bool workerModulesReady() const noexcept;
        uint64_t workerTelemetryMessageCount() const noexcept;
        std::array<bool, config::kElevatorCount>
        workerTelemetrySeen() const noexcept;

        std::array<ElevatorSnapshot, config::kElevatorCount>
        latestWorkerSnapshots() const;

    private Q_SLOTS:
        void onSimulationTick();
        void pollWorkerTelemetry();
        void onSubmitHallUp();
        void onSubmitHallDown();
        void onHallFloorChanged(int floor);
        void onCabinFloorClicked(int floor);
        void onBoardPassenger();
        void onAlightPassenger();
        void onCarAlgoChanged(int index);
        void onDispAlgoChanged(int index);
        void onEmergencyRecallToggled(bool checked);
        void onInjectFault();
        void onResolveFault();
        void onTestBankerSafeRequest();
        void onTestDeadlockDetection();

    private:
        void buildUi();
        void buildEnergyPanel(QTabWidget *rightTabs);
        void buildDispatcherPanel(QTabWidget *rightTabs);
        void appendLogLine(const QString &text);
        void refreshTelemetryTable(const std::array<ElevatorSnapshot, config::kElevatorCount> &snaps);
        void refreshDispatcherPanel();
        void refreshEnergyTable();
        void refreshMaintenancePanel(
            const ipc::EnergyMaintenanceUpdatePayload &data);

        car_controller::CarController controller_;
        dispatcher::Dispatcher dispatcher_;
        energy_maintenance::EnergyMonitor energyMonitor_;
        energy_maintenance::MaintenanceManager maintenance_;
        persistence::DatabaseManager database_;

        processes::Supervisor supervisor_;

        bool workerModulesReady_ = false;

        std::array<ElevatorSnapshot, config::kElevatorCount>
            workerSnapshots_{};

        std::array<bool, config::kElevatorCount>
            workerTelemetrySeen_{{false, false, false}};

        uint64_t workerTelemetryCount_ = 0;

        std::array<ElevatorSnapshot, config::kElevatorCount> previousSnapshots_{};
        uint64_t nextCabinReqId_ = 1;
        uint64_t tickCounter_ = 0;

        QTimer *simTimer_ = nullptr;
        QTimer *workerIpcTimer_ = nullptr;
        QLabel *workerConnectionLabel_ = nullptr;
        ElevatorShaftWidget *shaftWidget_ = nullptr;

        // Hall & Cabin controls
        QSpinBox *hallFloorSpin_ = nullptr;
        QSpinBox *hallPrioritySpin_ = nullptr;
        QPushButton *hallUpBtn_ = nullptr;
        QPushButton *hallDownBtn_ = nullptr;

        car_controller::CarControllerPanel *carPanel_ = nullptr;
        QComboBox *cabinCarCombo_ = nullptr;
        QPushButton *boardBtn_ = nullptr;
        QPushButton *alightBtn_ = nullptr;

        // Algorithm & Emergency controls
        QComboBox *carAlgoCombo_ = nullptr;
        QComboBox *dispAlgoCombo_ = nullptr;
        QCheckBox *emergencyRecallCheck_ = nullptr;

        // Fault & OS Resource panels
        QComboBox *faultCarCombo_ = nullptr;
        QComboBox *faultTypeCombo_ = nullptr;
        QPushButton *injectFaultBtn_ = nullptr;
        QPushButton *resolveFaultBtn_ = nullptr;
        QLabel *osAlgoResultLabel_ = nullptr;

        // Live telemetry, energy & event log widgets
        QTableWidget *telemetryTable_ = nullptr;
        QTableWidget *dispatcherQueueTable_ = nullptr;
        QLabel *dispatcherAlgorithmLabel_ = nullptr;
        QLabel *dispatcherStatsLabel_ = nullptr;

        QHash<quint64, ipc::DispatcherRequestUpdatePayload>
            dispatcherRequests_;

        ipc::DispatcherStatsUpdatePayload workerDispatcherStats_{};
        QTableWidget *energyTable_ = nullptr;
        ipc::EnergyMaintenanceUpdatePayload
            workerMaintenanceSnapshot_{};

        QTableWidget *maintenanceHistoryTable_ = nullptr;

        QLabel *resourceAvailabilityLabel_ = nullptr;

        bool workerMaintenanceSnapshotReceived_ = false;
        QLabel *statsBannerLabel_ = nullptr;
        QPlainTextEdit *eventLogView_ = nullptr;
    };

} // namespace elevator::gui
