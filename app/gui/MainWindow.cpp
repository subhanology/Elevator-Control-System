#include "gui/MainWindow.h"

#include <QDateTime>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QSplitter>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>

namespace elevator::gui
{

    MainWindow::MainWindow(const std::string &dbPath, QWidget *parent)
        : QMainWindow(parent),
          controller_(120, 80),
          dispatcher_(SchedulingAlgorithm::PRIORITY, 1000),
          database_(dbPath)
    {
        setWindowTitle("B2 – Intelligent Elevator Control & Management System (Qt6 Dashboard)");
        resize(1280, 780);

        database_.openAndInitialize();
        const auto recovered = database_.recoverSystemState();
        controller_.restoreElevatorStates(recovered.elevatorSnapshots);

        maintenance_.configureResourcePool(
            {3, 3, 2},
            {"CarA-Maint", "CarB-Maint", "CarC-Maint"},
            {{2, 2, 1}, {2, 1, 2}, {1, 1, 1}},
            {{1, 0, 1}, {1, 1, 0}, {0, 0, 1}});

        buildUi();

        // Initialize snapshots for the three actual worker elevators.
        for (std::size_t i = 0;
             i < config::kElevatorCount;
             ++i)
        {
            workerSnapshots_[i].elevatorId = config::kElevatorIds[i];
        }

        const auto recentEvents = database_.getRecentSystemEvents(50);

        for (auto it = recentEvents.rbegin(); it != recentEvents.rend(); ++it)
        {
            const QString timestamp =
                QDateTime::fromMSecsSinceEpoch(
                    static_cast<qint64>(it->recordedAtMs))
                    .toString("yyyy-MM-dd HH:mm:ss");

            eventLogView_->appendPlainText(
                QString("[%1] [%2] [%3] [%4] %5")
                    .arg(timestamp)
                    .arg(QString::fromStdString(it->moduleName))
                    .arg(QString::fromStdString(it->eventType))
                    .arg(QString::fromStdString(it->severity))
                    .arg(QString::fromStdString(it->details)));
        }

        workerModulesReady_ = supervisor_.startAllModules();

        if (workerModulesReady_)
        {
            workerConnectionLabel_->setText(
                "Worker IPC: CONNECTED (A, B, C)");

            workerConnectionLabel_->setStyleSheet(
                "color: #16a34a; font-weight: bold;");
        }
        else
        {
            workerConnectionLabel_->setText(
                "Worker IPC: CONNECTION FAILED");

            workerConnectionLabel_->setStyleSheet(
                "color: #dc2626; font-weight: bold;");
        }

        database_.logSystemEvent(ModuleId::GUI, "GUI_STARTED", "INFO",
                                 "Qt6 Control Center initialized; recovered " +
                                     std::to_string(recovered.recoveredElevatorCount) + " snapshots");
        appendLogLine(QString("[INIT] Qt6 Control Center started (DB: %1 | Recovered snapshots: %2)")
                          .arg(QString::fromStdString(dbPath))
                          .arg(recovered.recoveredElevatorCount));

        onHallFloorChanged(hallFloorSpin_->value());
        refreshTelemetryTable(previousSnapshots_);
        refreshEnergyTable();

        // Poll worker IPC without blocking the Qt event loop.
        workerIpcTimer_ = new QTimer(this);

        connect(
            workerIpcTimer_,
            &QTimer::timeout,
            this,
            &MainWindow::pollWorkerTelemetry);

        if (workerModulesReady_)
        {
            workerIpcTimer_->start(20);
        }
    }

    MainWindow::~MainWindow()
    {

        if (workerIpcTimer_ != nullptr)
        {
            workerIpcTimer_->stop();
        }

        if (simTimer_ != nullptr)
        {
            simTimer_->stop();
        }

        if (workerModulesReady_)
        {
            supervisor_.stopAllModules();
            workerModulesReady_ = false;
        }

        database_.close();
    }

    void MainWindow::buildUi()
    {
        auto *central = new QWidget(this);
        setCentralWidget(central);

        auto *rootLayout = new QHBoxLayout(central);
        auto *splitter = new QSplitter(Qt::Horizontal, central);
        rootLayout->addWidget(splitter);

        // Left: 10-Floor 3-Shaft Visual Simulation
        shaftWidget_ = new ElevatorShaftWidget(splitter);
        splitter->addWidget(shaftWidget_);

        // Right: Tabbed Control & Live Telemetry Panels
        auto *rightTabs = new QTabWidget(splitter);
        splitter->addWidget(rightTabs);
        splitter->setStretchFactor(0, 5);
        splitter->setStretchFactor(1, 6);

        // --- Tab 1: Operations & Controls ---
        auto *opsTab = new QWidget(rightTabs);
        auto *opsLayout = new QVBoxLayout(opsTab);

        workerConnectionLabel_ =
            new QLabel("Worker IPC: STARTING...", opsTab);

        opsLayout->addWidget(workerConnectionLabel_);

        // 1. Hall Call Panel
        auto *hallGroup = new QGroupBox("1. Building Hall Call Panel (Floors 1–10)", opsTab);
        auto *hallLayout = new QHBoxLayout(hallGroup);
        hallLayout->addWidget(new QLabel("Floor:", hallGroup));
        hallFloorSpin_ = new QSpinBox(hallGroup);
        hallFloorSpin_->setRange(config::kMinFloor, config::kMaxFloor);
        hallFloorSpin_->setValue(1);
        hallLayout->addWidget(hallFloorSpin_);

        hallLayout->addWidget(new QLabel("Priority:", hallGroup));
        hallPrioritySpin_ = new QSpinBox(hallGroup);
        hallPrioritySpin_->setRange(1, 5);
        hallPrioritySpin_->setValue(2);
        hallLayout->addWidget(hallPrioritySpin_);

        hallUpBtn_ = new QPushButton("Call UP ▲", hallGroup);
        hallDownBtn_ = new QPushButton("Call DOWN ▼", hallGroup);
        hallLayout->addWidget(hallUpBtn_);
        hallLayout->addWidget(hallDownBtn_);
        opsLayout->addWidget(hallGroup);

        connect(hallFloorSpin_, QOverload<int>::of(&QSpinBox::valueChanged),
                this, &MainWindow::onHallFloorChanged);
        connect(hallUpBtn_, &QPushButton::clicked, this, &MainWindow::onSubmitHallUp);
        connect(hallDownBtn_, &QPushButton::clicked, this, &MainWindow::onSubmitHallDown);

        // 2. Cabin & Passenger Panel
        auto *cabinGroup = new QGroupBox("2. Cabin Destination & Passenger Load", opsTab);
        auto *cabinVBox = new QVBoxLayout(cabinGroup);
        auto *cabinTopRow = new QHBoxLayout();
        cabinTopRow->addWidget(new QLabel("Select Elevator:", cabinGroup));
        cabinCarCombo_ = new QComboBox(cabinGroup);
        cabinCarCombo_->addItems({"Elevator A", "Elevator B", "Elevator C"});
        cabinTopRow->addWidget(cabinCarCombo_);

        boardBtn_ = new QPushButton("Board +1 Passenger", cabinGroup);
        alightBtn_ = new QPushButton("Alight -1 Passenger", cabinGroup);
        cabinTopRow->addWidget(boardBtn_);
        cabinTopRow->addWidget(alightBtn_);
        cabinVBox->addLayout(cabinTopRow);

        auto *floorGrid = new QGridLayout();
        for (int f = config::kMinFloor; f <= config::kMaxFloor; ++f)
        {
            auto *btn = new QPushButton(QString("Floor %1").arg(f), cabinGroup);
            connect(btn, &QPushButton::clicked, this, [this, f]()
                    { onCabinFloorClicked(f); });
            floorGrid->addWidget(btn, (f - 1) / 5, (f - 1) % 5);
        }
        cabinVBox->addLayout(floorGrid);
        opsLayout->addWidget(cabinGroup);

        connect(boardBtn_, &QPushButton::clicked, this, &MainWindow::onBoardPassenger);
        connect(alightBtn_, &QPushButton::clicked, this, &MainWindow::onAlightPassenger);

        // 3. Scheduling Algorithms & Emergency Recall
        auto *schedGroup = new QGroupBox("3. Scheduling Algorithms & Emergency Controls", opsTab);
        auto *schedLayout = new QHBoxLayout(schedGroup);

        schedLayout->addWidget(new QLabel("Car Scheduler:", schedGroup));
        carAlgoCombo_ = new QComboBox(schedGroup);
        carAlgoCombo_->addItems({"LOOK (Boundary-Optimized)", "SCAN (Full-Sweep)"});
        schedLayout->addWidget(carAlgoCombo_);

        schedLayout->addWidget(new QLabel("Dispatcher:", schedGroup));
        dispAlgoCombo_ = new QComboBox(schedGroup);
        dispAlgoCombo_->addItems({"PRIORITY + Aging", "FCFS"});
        schedLayout->addWidget(dispAlgoCombo_);

        emergencyRecallCheck_ = new QCheckBox("EMERGENCY RECALL (Floor 1)", schedGroup);
        emergencyRecallCheck_->setStyleSheet("QCheckBox { color: #ef4444; font-weight: bold; }");
        schedLayout->addWidget(emergencyRecallCheck_);
        opsLayout->addWidget(schedGroup);

        connect(carAlgoCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, &MainWindow::onCarAlgoChanged);
        connect(dispAlgoCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, &MainWindow::onDispAlgoChanged);
        connect(emergencyRecallCheck_, &QCheckBox::toggled,
                this, &MainWindow::onEmergencyRecallToggled);

        // 4. Live Telemetry Table
        telemetryTable_ = new QTableWidget(3, 9, opsTab);

        telemetryTable_->setHorizontalHeaderLabels({"Car",
                                                    "Floor",
                                                    "Dir",
                                                    "State",
                                                    "Doors",
                                                    "Load",
                                                    "Distance / Trips",
                                                    "Assigned Stops",
                                                    "Recall Progress"});
        telemetryTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        telemetryTable_->verticalHeader()->setVisible(false);
        telemetryTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        opsLayout->addWidget(telemetryTable_);

        // Live Dispatcher Queue Panel
        auto *dispatcherGroup =
            new QGroupBox("Dispatcher Control Panel — Live Hall Calls", opsTab);

        auto *dispatcherLayout = new QVBoxLayout(dispatcherGroup);

        dispatcherAlgorithmLabel_ =
            new QLabel("Active Algorithm: Waiting for worker...", dispatcherGroup);

        dispatcherStatsLabel_ =
            new QLabel("Requests: Waiting for worker data...", dispatcherGroup);

        dispatcherLayout->addWidget(dispatcherAlgorithmLabel_);
        dispatcherLayout->addWidget(dispatcherStatsLabel_);

        dispatcherQueueTable_ = new QTableWidget(0, 7, dispatcherGroup);

        dispatcherQueueTable_->setHorizontalHeaderLabels({"Request ID",
                                                          "Floor",
                                                          "Direction",
                                                          "Priority",
                                                          "Assigned Car",
                                                          "Status",
                                                          "Wait (ms)"});

        dispatcherQueueTable_->horizontalHeader()->setSectionResizeMode(
            QHeaderView::Stretch);

        dispatcherQueueTable_->verticalHeader()->setVisible(false);

        dispatcherQueueTable_->setEditTriggers(
            QAbstractItemView::NoEditTriggers);

        dispatcherQueueTable_->setSelectionBehavior(
            QAbstractItemView::SelectRows);

        dispatcherLayout->addWidget(dispatcherQueueTable_);

        opsLayout->addWidget(dispatcherGroup);

        statsBannerLabel_ = new QLabel("Dispatcher Stats: Ready", opsTab);
        opsLayout->addWidget(statsBannerLabel_);

        rightTabs->addTab(opsTab, "Operations & Telemetry");

        // --- Tab 2: Energy, Maintenance & OS Resource Algorithms ---
        auto *maintTab = new QWidget(rightTabs);
        auto *maintLayout = new QVBoxLayout(maintTab);

        auto *faultGroup = new QGroupBox("Simulated Fault Injection & Recovery", maintTab);
        auto *faultLayout = new QHBoxLayout(faultGroup);
        faultCarCombo_ = new QComboBox(faultGroup);
        faultCarCombo_->addItems({"Elevator A", "Elevator B", "Elevator C"});
        faultLayout->addWidget(faultCarCombo_);

        faultTypeCombo_ = new QComboBox(faultGroup);
        faultTypeCombo_->addItems({"DOOR_MALFUNCTION",
                                   "MOTOR_MALFUNCTION",
                                   "SENSOR_MALFUNCTION",
                                   "MAINTENANCE_WARNING"});
        faultLayout->addWidget(faultTypeCombo_);

        injectFaultBtn_ = new QPushButton("Inject Simulated Fault", faultGroup);
        resolveFaultBtn_ = new QPushButton("Resolve Active Fault", faultGroup);
        faultLayout->addWidget(injectFaultBtn_);
        faultLayout->addWidget(resolveFaultBtn_);
        maintLayout->addWidget(faultGroup);

        connect(injectFaultBtn_, &QPushButton::clicked, this, &MainWindow::onInjectFault);
        connect(resolveFaultBtn_, &QPushButton::clicked, this, &MainWindow::onResolveFault);

        auto *osGroup = new QGroupBox("OS Resource Allocation & Deadlock Prevention", maintTab);
        auto *osVBox = new QVBoxLayout(osGroup);
        auto *osBtnRow = new QHBoxLayout();
        auto *bankerBtn = new QPushButton("Run Banker's Safety Check", osGroup);
        auto *deadlockBtn = new QPushButton("Run Deadlock Detector", osGroup);
        osBtnRow->addWidget(bankerBtn);
        osBtnRow->addWidget(deadlockBtn);
        osVBox->addLayout(osBtnRow);

        osAlgoResultLabel_ = new QLabel(
            "Banker's Pool: {3 Technicians, 3 Service Bays, 2 Spare-Part Kits} | Ready", osGroup);
        osAlgoResultLabel_->setWordWrap(true);
        osVBox->addWidget(osAlgoResultLabel_);
        maintLayout->addWidget(osGroup);

        connect(bankerBtn, &QPushButton::clicked, this, &MainWindow::onTestBankerSafeRequest);
        connect(deadlockBtn, &QPushButton::clicked, this, &MainWindow::onTestDeadlockDetection);

        energyTable_ = new QTableWidget(3, 6, maintTab);

        energyTable_->setHorizontalHeaderLabels(
            {"Elevator",
             "Total Energy (kWh)",
             "Moving Energy (kWh)",
             "Idle Energy (kWh)",
             "Floors Travelled",
             "Operating Cycles"});
        energyTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        energyTable_->verticalHeader()->setVisible(false);
        energyTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        maintLayout->addWidget(energyTable_);

        resourceAvailabilityLabel_ = new QLabel(
            "Worker resources: waiting for Energy & Maintenance snapshot...", maintTab);
        resourceAvailabilityLabel_->setWordWrap(true);
        maintLayout->addWidget(resourceAvailabilityLabel_);

        maintenanceHistoryTable_ = new QTableWidget(0, 8, maintTab);
        maintenanceHistoryTable_->setHorizontalHeaderLabels(
            {"ID", "Elevator", "Fault", "Severity", "Status",
             "Restricted", "Description", "Technician"});
        maintenanceHistoryTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        maintenanceHistoryTable_->horizontalHeader()->setStretchLastSection(true);
        maintenanceHistoryTable_->verticalHeader()->setVisible(false);
        maintenanceHistoryTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        maintenanceHistoryTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        maintLayout->addWidget(maintenanceHistoryTable_);

        rightTabs->addTab(maintTab, "Energy, Faults & OS Algorithms");

        // --- Tab 3: Live Event & SQLite3 Log ---
        auto *logTab = new QWidget(rightTabs);
        auto *logLayout = new QVBoxLayout(logTab);
        eventLogView_ = new QPlainTextEdit(logTab);
        eventLogView_->setReadOnly(true);
        logLayout->addWidget(eventLogView_);
        rightTabs->addTab(logTab, "System & SQLite3 Log");
    }

    void MainWindow::appendLogLine(const QString &text)
    {
        if (eventLogView_ == nullptr)
        {
            return;
        }
        const QString ts = QDateTime::currentDateTime().toString("HH:mm:ss.zzz");
        eventLogView_->appendPlainText(QString("[%1] %2").arg(ts, text));
    }

    void MainWindow::onHallFloorChanged(int floor)
    {
        hallUpBtn_->setEnabled(floor < config::kMaxFloor);
        hallDownBtn_->setEnabled(floor > config::kMinFloor);
    }

    void MainWindow::triggerHallCall(
        int floor,
        Direction direction,
        int priority)
    {
        if (dispatcher_.isEmergencyRecallActive())
        {
            appendLogLine("[HALL REJECTED] Emergency Recall is active; normal passenger service is suspended.");
            return;
        }
        if (!workerModulesReady_)
        {
            appendLogLine(
                "[IPC ERROR] Dispatcher worker is not connected.");
            return;
        }

        const bool sent = supervisor_.submitHallCallViaFifo(
            floor, direction, priority);

        if (!sent)
        {
            appendLogLine(
                "[IPC ERROR] Hall request could not reach Dispatcher.");
            return;
        }

        database_.logSystemEvent(
            ModuleId::GUI, "HALL_CALL_SUBMITTED", "INFO",
            "Hall call submitted: floor=" + std::to_string(floor) +
                ", direction=" + toString(direction) +
                ", priority=" + std::to_string(priority));

        appendLogLine(
            QString("[HALL] Floor %1 %2 Priority=%3 submitted to worker Dispatcher.")
                .arg(floor)
                .arg(toString(direction))
                .arg(priority));
    }

    void MainWindow::onSubmitHallUp()
    {
        triggerHallCall(hallFloorSpin_->value(), Direction::UP, hallPrioritySpin_->value());
    }

    void MainWindow::onSubmitHallDown()
    {
        triggerHallCall(hallFloorSpin_->value(), Direction::DOWN, hallPrioritySpin_->value());
    }

    void MainWindow::triggerCabinDestination(char elevatorId, int floor)
    {
        if (dispatcher_.isEmergencyRecallActive())
        {
            appendLogLine(QString("[CABIN REJECTED] Emergency Recall is active; Elevator %1 cannot accept new destinations.")
                              .arg(QChar(elevatorId)));
            return;
        }
        if (!workerModulesReady_)
        {
            appendLogLine("[CABIN ERROR] Car Controller worker is not connected.");
            return;
        }

        auto command = ipc::makeEnvelope(
            ipc::MessageType::CABIN_DESTINATION,
            ModuleId::SUPERVISOR,
            ModuleId::CAR_CONTROLLER);
        command.payload.carControl.elevatorId = elevatorId;
        command.payload.carControl.floor = floor;

        if (!supervisor_.sendCommandToModule(ModuleId::CAR_CONTROLLER, command))
        {
            appendLogLine("[CABIN ERROR] Destination request could not reach Car Controller worker.");
            return;
        }

        CabinRequest cab{};
        cab.requestId = nextCabinReqId_++;
        cab.elevatorId = elevatorId;
        cab.destinationFloor = floor;
        cab.requestTimestampMs =
            static_cast<uint64_t>(QDateTime::currentMSecsSinceEpoch());
        cab.completed = false;
        database_.upsertCabinRequest(cab);
        database_.logSystemEvent(
            ModuleId::GUI, "CABIN_DESTINATION_SUBMITTED", "INFO",
            "Cabin destination submitted: elevator=" + std::string(1, elevatorId) +
                ", floor=" + std::to_string(floor));

        appendLogLine(QString("[CABIN] Destination Floor %1 sent to Elevator %2 worker.")
                          .arg(floor)
                          .arg(QChar(elevatorId)));
    }

    void MainWindow::onCabinFloorClicked(int floor)
    {
        const char carId = config::kElevatorIds[
            static_cast<std::size_t>(cabinCarCombo_->currentIndex())];
        triggerCabinDestination(carId, floor);
    }

    void MainWindow::onBoardPassenger()
    {
        if (!workerModulesReady_)
        {
            appendLogLine("[PASSENGER ERROR] Car Controller worker is not connected.");
            return;
        }

        const char carId = config::kElevatorIds[
            static_cast<std::size_t>(cabinCarCombo_->currentIndex())];
        auto command = ipc::makeEnvelope(
            ipc::MessageType::BOARD_PASSENGER,
            ModuleId::SUPERVISOR,
            ModuleId::CAR_CONTROLLER);
        command.payload.carControl.elevatorId = carId;
        command.payload.carControl.passengerCount = 1;

        const bool sent = supervisor_.sendCommandToModule(
            ModuleId::CAR_CONTROLLER, command);
        appendLogLine(sent
            ? QString("[PASSENGER] Board +1 command sent to Elevator %1 worker.").arg(QChar(carId))
            : QString("[PASSENGER ERROR] Board command failed for Elevator %1.").arg(QChar(carId)));
    }

    void MainWindow::onAlightPassenger()
    {
        if (!workerModulesReady_)
        {
            appendLogLine("[PASSENGER ERROR] Car Controller worker is not connected.");
            return;
        }

        const char carId = config::kElevatorIds[
            static_cast<std::size_t>(cabinCarCombo_->currentIndex())];
        auto command = ipc::makeEnvelope(
            ipc::MessageType::ALIGHT_PASSENGER,
            ModuleId::SUPERVISOR,
            ModuleId::CAR_CONTROLLER);
        command.payload.carControl.elevatorId = carId;
        command.payload.carControl.passengerCount = 1;

        const bool sent = supervisor_.sendCommandToModule(
            ModuleId::CAR_CONTROLLER, command);
        appendLogLine(sent
            ? QString("[PASSENGER] Alight -1 command sent to Elevator %1 worker.").arg(QChar(carId))
            : QString("[PASSENGER ERROR] Alight command failed for Elevator %1.").arg(QChar(carId)));
    }

    void MainWindow::onCarAlgoChanged(int index)
    {
        const SchedulingAlgorithm algo =
            (index == 1) ? SchedulingAlgorithm::SCAN : SchedulingAlgorithm::LOOK;
        controller_.setSchedulingAlgorithm(algo);
        appendLogLine(QString("[CONFIG] Car Controller algorithm set to %1")
                          .arg(index == 1 ? "SCAN" : "LOOK"));
    }

    void MainWindow::onDispAlgoChanged(int index)
    {
        if (!workerModulesReady_)
        {
            appendLogLine(
                "[IPC ERROR] Cannot change Dispatcher algorithm: worker unavailable.");
            return;
        }

        const SchedulingAlgorithm algorithm =
            (index == 1)
                ? SchedulingAlgorithm::FCFS
                : SchedulingAlgorithm::PRIORITY;

        auto command = ipc::makeEnvelope(
            ipc::MessageType::SET_DISPATCH_ALGORITHM,
            ModuleId::SUPERVISOR,
            ModuleId::DISPATCHER);

        command.payload.setDispatchAlgorithm.algorithm =
            static_cast<uint8_t>(algorithm);

        if (!supervisor_.sendCommandToModule(
                ModuleId::DISPATCHER, command))
        {
            appendLogLine(
                "[IPC ERROR] Failed to send Dispatcher algorithm command.");

            return;
        }

        appendLogLine(
            QString("[IPC] Requested Dispatcher algorithm: %1")
                .arg(index == 1 ? "FCFS" : "PRIORITY + Aging"));
    }

    void MainWindow::triggerEmergencyRecall(bool activate)
    {
        dispatcher_.setEmergencyRecallActive(activate);
        if (workerModulesReady_)
        {
            auto command = ipc::makeEnvelope(
                ipc::MessageType::EMERGENCY_RECALL,
                ModuleId::SUPERVISOR,
                ModuleId::DISPATCHER);

            command.payload.emergencyRecall.activate =
                activate ? 1 : 0;

            command.payload.emergencyRecall.recallFloor =
                config::kMinFloor;

            if (!supervisor_.sendCommandToModule(
                    ModuleId::DISPATCHER, command))
            {
                appendLogLine("[EMERGENCY ERROR] Failed to notify Dispatcher.");
            }

            // Dispatcher pauses/rejects new passenger requests. The separate
            // Car Controller command invokes killpg(SIGRTMIN) for all car workers.
            auto carCommand = ipc::makeEnvelope(
                ipc::MessageType::EMERGENCY_RECALL,
                ModuleId::SUPERVISOR,
                ModuleId::CAR_CONTROLLER);
            carCommand.payload.emergencyRecall.activate = activate ? 1 : 0;
            carCommand.payload.emergencyRecall.recallFloor = config::kMinFloor;

            if (!supervisor_.sendCommandToModule(
                    ModuleId::CAR_CONTROLLER, carCommand))
            {
                appendLogLine("[EMERGENCY ERROR] Failed to notify Car Controller.");
            }
        }
        if (activate)
        {
            controller_.triggerEmergencyRecallAll();
            database_.logSystemEvent(ModuleId::SUPERVISOR, "EMERGENCY_RECALL", "CRITICAL",
                                     "All elevators recalled to Floor 1");
            appendLogLine("[EMERGENCY] Emergency Recall ACTIVATED -> All cars returning to Floor 1");
        }
        else
        {
            controller_.clearEmergencyRecallAll();
            database_.logSystemEvent(ModuleId::SUPERVISOR, "EMERGENCY_CLEARED", "INFO",
                                     "Emergency recall cleared; normal dispatch resumed");
            appendLogLine("[EMERGENCY] Emergency Recall CLEARED -> Normal dispatch resumed");
        }
    }

    void MainWindow::onEmergencyRecallToggled(bool checked)
    {
        triggerEmergencyRecall(checked);
    }

    void MainWindow::triggerFaultSimulation(char elevatorId, FaultType faultType)
    {
        if (!workerModulesReady_)
        {
            appendLogLine("[FAULT ERROR] Energy & Maintenance worker is not connected.");
            return;
        }

        auto command = ipc::makeEnvelope(
            ipc::MessageType::REPORT_MAINTENANCE_FAULT,
            ModuleId::SUPERVISOR, ModuleId::ENERGY_MAINTENANCE);
        command.payload.maintenanceFaultCommand.elevatorId = elevatorId;
        command.payload.maintenanceFaultCommand.faultType = faultType;

        if (!supervisor_.sendCommandToModule(ModuleId::ENERGY_MAINTENANCE, command))
        {
            appendLogLine("[FAULT ERROR] Could not send fault to Energy & Maintenance worker.");
            return;
        }

        appendLogLine(QString("[FAULT] %1 reported for Elevator %2; awaiting worker snapshot.")
            .arg(energy_maintenance::toString(faultType)).arg(QChar(elevatorId)));
    }

    void MainWindow::onInjectFault()
    {
        const char carId = config::kElevatorIds[static_cast<std::size_t>(faultCarCombo_->currentIndex())];
        FaultType ft = FaultType::DOOR_MALFUNCTION;
        switch (faultTypeCombo_->currentIndex())
        {
        case 0:
            ft = FaultType::DOOR_MALFUNCTION;
            break;
        case 1:
            ft = FaultType::MOTOR_MALFUNCTION;
            break;
        case 2:
            ft = FaultType::SENSOR_MALFUNCTION;
            break;
        default:
            ft = FaultType::MAINTENANCE_WARNING;
            break;
        }
        triggerFaultSimulation(carId, ft);
    }

    void MainWindow::triggerResolveLatestFault()
    {
        if (!workerModulesReady_ || !workerMaintenanceSnapshotReceived_)
        {
            appendLogLine("[MAINT ERROR] No live Energy & Maintenance snapshot is available.");
            return;
        }

        const auto &snapshot = workerMaintenanceSnapshot_;
        for (uint32_t i = 0; i < snapshot.historyCount; ++i)
        {
            const auto &record = snapshot.records[i];
            if (record.resolved != 0)
                continue;

            auto command = ipc::makeEnvelope(
                ipc::MessageType::RESOLVE_MAINTENANCE_FAULT,
                ModuleId::SUPERVISOR, ModuleId::ENERGY_MAINTENANCE);
            command.payload.maintenanceFaultCommand.elevatorId = record.elevatorId;
            command.payload.maintenanceFaultCommand.faultType = record.faultType;
            command.payload.maintenanceFaultCommand.maintenanceId = record.maintenanceId;

            if (supervisor_.sendCommandToModule(ModuleId::ENERGY_MAINTENANCE, command))
                appendLogLine(QString("[MAINT] Resolve request sent for fault #%1 on Elevator %2.")
                    .arg(static_cast<qulonglong>(record.maintenanceId)).arg(QChar(record.elevatorId)));
            else
                appendLogLine("[MAINT ERROR] Could not send fault-resolution request.");
            return;
        }

        appendLogLine("[MAINT] No active faults are present in the worker queue.");
    }

    void MainWindow::onResolveFault()
    {
        triggerResolveLatestFault();
    }

    void MainWindow::onTestBankerSafeRequest()
    {
        if (!workerModulesReady_)
        {
            appendLogLine("[BANKER ERROR] Energy & Maintenance worker is not connected.");
            return;
        }

        auto command = ipc::makeEnvelope(
            ipc::MessageType::RUN_BANKER_CHECK,
            ModuleId::SUPERVISOR, ModuleId::ENERGY_MAINTENANCE);
        if (!supervisor_.sendCommandToModule(ModuleId::ENERGY_MAINTENANCE, command))
            appendLogLine("[BANKER ERROR] Could not send safety-check request.");
        else
            appendLogLine("[BANKER] Safety check requested from worker-side resource pool.");
    }

    void MainWindow::onTestDeadlockDetection()
    {
        if (!workerModulesReady_)
        {
            appendLogLine("[DEADLOCK ERROR] Energy & Maintenance worker is not connected.");
            return;
        }

        auto command = ipc::makeEnvelope(
            ipc::MessageType::RUN_DEADLOCK_CHECK,
            ModuleId::SUPERVISOR, ModuleId::ENERGY_MAINTENANCE);
        if (!supervisor_.sendCommandToModule(ModuleId::ENERGY_MAINTENANCE, command))
            appendLogLine("[DEADLOCK ERROR] Could not send detection request.");
        else
            appendLogLine("[DEADLOCK] Detection requested using worker-side resource state.");
    }

    void MainWindow::stepSimulationTick()
    {
        onSimulationTick();
    }

    void MainWindow::onSimulationTick()
    {
        // Elevator movement is controlled exclusively by worker processes.
        // GUI only refreshes supporting energy information here.
        refreshEnergyTable();
    }

    void MainWindow::refreshTelemetryTable(
        const std::array<ElevatorSnapshot, config::kElevatorCount> &snaps)
    {
        if (telemetryTable_ == nullptr)
        {
            return;
        }
        for (int r = 0; r < static_cast<int>(config::kElevatorCount); ++r)
        {
            const auto &s = snaps[r];
            telemetryTable_->setItem(r, 0, new QTableWidgetItem(QString(QChar(s.elevatorId))));
            telemetryTable_->setItem(r, 1, new QTableWidgetItem(QString::number(s.currentFloor)));
            telemetryTable_->setItem(r, 2, new QTableWidgetItem(toString(s.currentDirection)));
            telemetryTable_->setItem(r, 3, new QTableWidgetItem(toString(s.state)));
            telemetryTable_->setItem(r, 4, new QTableWidgetItem(toString(s.doorStatus)));
            telemetryTable_->setItem(
                r, 5, new QTableWidgetItem(QString("%1/%2").arg(s.occupancy).arg(s.maxCapacity)));
            telemetryTable_->setItem(
                r, 6,
                new QTableWidgetItem(
                    QString("%1 fl / %2 tr").arg(s.totalDistanceTravelled).arg(s.completedTrips)));
            QStringList stops;

            for (int floor = config::kMinFloor;
                 floor <= config::kMaxFloor;
                 ++floor)
            {
                if (s.pendingStops[static_cast<std::size_t>(floor)])
                {
                    stops << QString::number(floor);
                }
            }

            telemetryTable_->setItem(
                r, 7,
                new QTableWidgetItem(
                    stops.isEmpty() ? "-" : stops.join(", ")));

            QString recallProgress = "NORMAL";
            if (s.emergencyRecallActive)
            {
                if (s.state == ElevatorOperationalState::OUT_OF_SERVICE)
                    recallProgress = "FAILED";
                else if (s.currentFloor == config::kMinFloor &&
                         s.doorStatus == DoorStatus::CLOSED &&
                         s.currentDirection == Direction::NONE)
                    recallProgress = "COMPLETED";
                else
                    recallProgress = QString("RECALLING → F%1").arg(config::kMinFloor);
            }
            telemetryTable_->setItem(r, 8, new QTableWidgetItem(recallProgress));
        }
    }

    void MainWindow::refreshEnergyTable()
    {
        if (energyTable_ == nullptr)
            return;

        if (!workerMaintenanceSnapshotReceived_)
            return;

        const auto &data = workerMaintenanceSnapshot_;

        for (int r = 0; r < 3; ++r)
        {
            const auto &m = data.energy[r];

            energyTable_->setItem(
                r, 0,
                new QTableWidgetItem(QString(QChar(m.elevatorId))));

            energyTable_->setItem(
                r, 1,
                new QTableWidgetItem(
                    QString::number(m.totalKwh, 'f', 4)));

            energyTable_->setItem(
                r, 2,
                new QTableWidgetItem(
                    QString::number(m.movingKwh, 'f', 4)));

            energyTable_->setItem(
                r, 3,
                new QTableWidgetItem(
                    QString::number(m.idleKwh, 'f', 4)));

            energyTable_->setItem(
                r, 4,
                new QTableWidgetItem(
                    QString::number(m.floorsTravelled)));

            energyTable_->setItem(
                r, 5,
                new QTableWidgetItem(
                    QString::number(m.operatingCycles)));
        }
    }

    void MainWindow::refreshMaintenancePanel(
        const ipc::EnergyMaintenanceUpdatePayload &data)
    {
        if (resourceAvailabilityLabel_ != nullptr)
        {
            resourceAvailabilityLabel_->setText(
                QString("Worker resource availability — Technicians: %1/%2 | Service Bays: %3/%4 | Spare-Part Kits: %5/%6 | Active faults: %7")
                    .arg(data.availableTechnicians).arg(data.totalTechnicians)
                    .arg(data.availableServiceBays).arg(data.totalServiceBays)
                    .arg(data.availableSpareParts).arg(data.totalSpareParts)
                    .arg(data.activeFaultCount));
        }

        if (maintenanceHistoryTable_ != nullptr)
        {
            maintenanceHistoryTable_->setRowCount(static_cast<int>(data.historyCount));
            for (uint32_t row = 0; row < data.historyCount; ++row)
            {
                const auto &record = data.records[row];
                const int r = static_cast<int>(row);
                maintenanceHistoryTable_->setItem(r, 0, new QTableWidgetItem(QString::number(record.maintenanceId)));
                maintenanceHistoryTable_->setItem(r, 1, new QTableWidgetItem(QString(QChar(record.elevatorId))));
                maintenanceHistoryTable_->setItem(r, 2, new QTableWidgetItem(energy_maintenance::toString(record.faultType)));
                maintenanceHistoryTable_->setItem(r, 3, new QTableWidgetItem(QString::number(record.severity)));
                maintenanceHistoryTable_->setItem(r, 4, new QTableWidgetItem(record.resolved ? "Resolved" : "Active / Queued"));
                maintenanceHistoryTable_->setItem(r, 5, new QTableWidgetItem(record.restrictsElevator ? "Yes" : "No"));
                maintenanceHistoryTable_->setItem(r, 6, new QTableWidgetItem(QString::fromLocal8Bit(record.description)));
                maintenanceHistoryTable_->setItem(r, 7, new QTableWidgetItem(QString::fromLocal8Bit(record.technician)));
            }
        }

        if (osAlgoResultLabel_ != nullptr)
        {
            QStringList results;
            if (data.bankerResultAvailable)
                results << QString("Banker's Algorithm: %1 (%2 ns)")
                    .arg(data.bankerSafe ? "SAFE" : "UNSAFE")
                    .arg(static_cast<qulonglong>(data.bankerTimeNs));
            if (data.deadlockResultAvailable)
                results << QString("Deadlock Detection: %1 | Blocked tasks: %2 (%3 ns)")
                    .arg(data.deadlockDetected ? "DETECTED" : "No deadlock")
                    .arg(data.deadlockedTaskCount).arg(static_cast<qulonglong>(data.deadlockTimeNs));
            if (!results.isEmpty())
                osAlgoResultLabel_->setText(results.join("\n"));
        }
    }

    void MainWindow::refreshDispatcherPanel()
    {
        if (dispatcherQueueTable_ == nullptr ||
            dispatcherAlgorithmLabel_ == nullptr ||
            dispatcherStatsLabel_ == nullptr)
        {
            return;
        }

        // Display the active scheduling algorithm.
        const auto algorithm =
            static_cast<SchedulingAlgorithm>(
                workerDispatcherStats_.activeAlgorithm);

        QString algorithmName;

        switch (algorithm)
        {
        case SchedulingAlgorithm::FCFS:
            algorithmName = "FCFS";
            break;

        case SchedulingAlgorithm::PRIORITY:
            algorithmName = "PRIORITY + Aging";
            break;

        default:
            algorithmName = "Unknown";
            break;
        }

        dispatcherAlgorithmLabel_->setText(
            QString("Active Algorithm: %1").arg(algorithmName));

        // Display live Dispatcher statistics.
        dispatcherStatsLabel_->setText(
            QString("Total: %1 | Pending: %2 | Assigned: %3 | "
                    "Completed: %4 | Average Wait: %5 ms | Maximum Wait: %6 ms")
                .arg(workerDispatcherStats_.totalReceived)
                .arg(workerDispatcherStats_.pendingCount)
                .arg(workerDispatcherStats_.assignedCount)
                .arg(workerDispatcherStats_.completedCount)
                .arg(static_cast<double>(
                         workerDispatcherStats_.averageWaitingTimeMs),
                     0, 'f', 2)
                .arg(workerDispatcherStats_.maxWaitingTimeMs));

        // Sort request IDs for consistent table ordering.
        QList<quint64> requestIds = dispatcherRequests_.keys();

        std::sort(requestIds.begin(), requestIds.end());

        dispatcherQueueTable_->setRowCount(requestIds.size());

        int row = 0;

        for (quint64 requestId : requestIds)
        {
            const auto request = dispatcherRequests_.value(requestId);

            QString assignedCar =
                request.assignedElevator == '\0'
                    ? "-"
                    : QString(QChar(request.assignedElevator));

            QString requestStatus;

            switch (request.status)
            {
            case 0:
                requestStatus = "Pending";
                break;

            case 1:
                requestStatus = "Assigned";
                break;

            case 2:
                requestStatus = "Completed";
                break;

            default:
                requestStatus = "Unknown";
                break;
            }

            dispatcherQueueTable_->setItem(
                row, 0,
                new QTableWidgetItem(QString::number(request.requestId)));

            dispatcherQueueTable_->setItem(
                row, 1,
                new QTableWidgetItem(QString::number(request.floor)));

            dispatcherQueueTable_->setItem(
                row, 2,
                new QTableWidgetItem(toString(request.direction)));

            dispatcherQueueTable_->setItem(
                row, 3,
                new QTableWidgetItem(QString::number(request.priority)));

            dispatcherQueueTable_->setItem(
                row, 4,
                new QTableWidgetItem(assignedCar));

            dispatcherQueueTable_->setItem(
                row, 5,
                new QTableWidgetItem(requestStatus));

            dispatcherQueueTable_->setItem(
                row, 6,
                new QTableWidgetItem(
                    QString::number(request.waitingTimeMs)));

            ++row;
        }
    }

    dispatcher::DispatcherStats MainWindow::currentDispatcherStats() const
    {
        dispatcher::DispatcherStats stats{};

        stats.activeAlgorithm =
            static_cast<SchedulingAlgorithm>(
                workerDispatcherStats_.activeAlgorithm);

        stats.totalReceived = workerDispatcherStats_.totalReceived;
        stats.pendingCount = workerDispatcherStats_.pendingCount;
        stats.assignedCount = workerDispatcherStats_.assignedCount;
        stats.completedCount = workerDispatcherStats_.completedCount;

        stats.averageWaitingTimeMs =
            static_cast<double>(
                workerDispatcherStats_.averageWaitingTimeMs);

        stats.maxWaitingTimeMs =
            workerDispatcherStats_.maxWaitingTimeMs;

        return stats;
    }

    persistence::TableRowCounts MainWindow::currentDatabaseCounts() const
    {
        return database_.getTableRowCounts();
    }

    bool MainWindow::workerModulesReady() const noexcept
    {
        return workerModulesReady_;
    }

    uint64_t MainWindow::workerTelemetryMessageCount() const noexcept
    {
        return workerTelemetryCount_;
    }

    std::array<bool, config::kElevatorCount>
    MainWindow::workerTelemetrySeen() const noexcept
    {
        return workerTelemetrySeen_;
    }

    std::array<ElevatorSnapshot, config::kElevatorCount>
    MainWindow::latestWorkerSnapshots() const
    {
        return workerSnapshots_;
    }

    void MainWindow::pollWorkerTelemetry()
    {
        if (!workerModulesReady_)
            return;

        constexpr int MAX_MESSAGES_PER_TICK = 32;

        for (int i = 0; i < MAX_MESSAGES_PER_TICK; ++i)
        {
            ipc::IPCEnvelope message{};

            const auto status =
                supervisor_.receiveMessageFromModule(
                    ModuleId::CAR_CONTROLLER,
                    message,
                    0);

            if (status == ipc::ChannelPollStatus::TIMEOUT)
                break;

            if (status != ipc::ChannelPollStatus::MESSAGE_READY)
                break;

            if (message.header.type !=
                ipc::MessageType::ELEVATOR_TELEMETRY)
                continue;

            if (message.header.sender != ModuleId::CAR_CONTROLLER ||
                message.header.receiver != ModuleId::SUPERVISOR)
                continue;

            const auto &data = message.payload.telemetry;

            std::size_t index = config::kElevatorCount;

            for (std::size_t j = 0;
                 j < config::kElevatorCount;
                 ++j)
            {
                if (config::kElevatorIds[j] == data.elevatorId)
                {
                    index = j;
                    break;
                }
            }

            if (index >= config::kElevatorCount)
                continue;

            auto &snapshot = workerSnapshots_[index];

            snapshot.elevatorId = data.elevatorId;
            snapshot.currentFloor = data.currentFloor;
            snapshot.currentDirection = data.currentDirection;
            snapshot.state = data.state;
            snapshot.doorStatus = data.doorStatus;
            snapshot.occupancy = data.occupancy;
            snapshot.maxCapacity = data.maxCapacity;
            snapshot.available = data.available != 0;

            snapshot.totalDistanceTravelled =
                data.totalDistanceTravelled;

            snapshot.completedTrips = data.completedTrips;

            snapshot.nextTargetFloor = data.nextTargetFloor;
            snapshot.emergencyRecallActive =
                data.emergencyRecallActive != 0;

            snapshot.pendingStopCount = 0;

            for (int floor = config::kMinFloor;
                 floor <= config::kMaxFloor;
                 ++floor)
            {
                const bool pending =
                    (data.pendingStopsMask & (1U << floor)) != 0;

                snapshot.pendingStops[static_cast<std::size_t>(floor)] = pending;

                if (pending)
                    ++snapshot.pendingStopCount;
            }

            // Persist every telemetry snapshot received from a car worker.
            if (!database_.logElevatorTelemetry(snapshot))
            {
                appendLogLine("[DATABASE ERROR] Failed to persist elevator telemetry.");
            }

            workerTelemetrySeen_[index] = true;
            ++workerTelemetryCount_;
        }

        // Receive live Dispatcher queue and statistics updates.
        for (int i = 0; i < MAX_MESSAGES_PER_TICK; ++i)
        {
            ipc::IPCEnvelope message{};

            const auto status =
                supervisor_.receiveMessageFromModule(
                    ModuleId::DISPATCHER,
                    message,
                    0);

            if (status == ipc::ChannelPollStatus::TIMEOUT)
                break;

            if (status != ipc::ChannelPollStatus::MESSAGE_READY)
                break;

            if (message.header.sender != ModuleId::DISPATCHER ||
                message.header.receiver != ModuleId::SUPERVISOR)
            {
                continue;
            }

            switch (message.header.type)
            {
            case ipc::MessageType::DISPATCHER_REQUEST_UPDATE:
            {
                const auto &request =
                    message.payload.dispatcherRequestUpdate;

dispatcherRequests_.insert(
                    static_cast<quint64>(request.requestId),
                    request);

// Persist the actual request received from the Dispatcher worker.
HallRequest hallRequest{};
hallRequest.requestId = request.requestId;
hallRequest.floor = request.floor;
hallRequest.direction = request.direction;
hallRequest.priority = request.priority;
hallRequest.assignedElevator = request.assignedElevator;
hallRequest.requestTimestampMs = request.requestTimestampMs;
hallRequest.assignmentTimestampMs = request.assignmentTimestampMs;
hallRequest.completed = (request.status == 2);

database_.upsertHallRequest(hallRequest);

break;
            }

            case ipc::MessageType::DISPATCHER_STATS_UPDATE:
            {
                workerDispatcherStats_ =
                    message.payload.dispatcherStatsUpdate;

                break;
            }

            default:
                break;
            }
        }

        // Receive the latest Energy & Maintenance worker snapshots.
        // This channel is independent from Dispatcher and Car Controller IPC.
        for (int i = 0; i < MAX_MESSAGES_PER_TICK; ++i)
        {
            ipc::IPCEnvelope message{};
            const auto status = supervisor_.receiveMessageFromModule(
                ModuleId::ENERGY_MAINTENANCE, message, 0);
            if (status == ipc::ChannelPollStatus::TIMEOUT)
                break;
            if (status != ipc::ChannelPollStatus::MESSAGE_READY)
                break;
            if (message.header.sender != ModuleId::ENERGY_MAINTENANCE ||
                message.header.receiver != ModuleId::SUPERVISOR ||
                message.header.type != ipc::MessageType::ENERGY_MAINTENANCE_UPDATE)
                continue;

            workerMaintenanceSnapshot_ = message.payload.energyMaintenanceUpdate;
            workerMaintenanceSnapshotReceived_ = true;

            // The Energy & Maintenance module owns the authoritative fault
            // history. Mirror each received record into the GUI database so
            // persistence/recovery and the dashboard use the same worker data.
            const auto &maintenanceSnapshot = workerMaintenanceSnapshot_;
            const uint32_t recordCount = std::min<uint32_t>(
                maintenanceSnapshot.historyCount,
                static_cast<uint32_t>(ipc::kMaxMaintenanceRecords));
            for (uint32_t recordIndex = 0; recordIndex < recordCount; ++recordIndex)
            {
                const auto &source = maintenanceSnapshot.records[recordIndex];
                if (source.maintenanceId == 0)
                    continue;

                energy_maintenance::MaintenanceRecord record{};
                record.maintenanceId = source.maintenanceId;
                record.elevatorId = source.elevatorId;
                record.faultType = source.faultType;
                record.severity = source.severity;
                record.restrictsElevator = source.restrictsElevator != 0;
                record.resolved = source.resolved != 0;
                record.technicianAssigned = source.technician;
                record.description = source.description;
                record.createdAtMs = source.createdAtMs;
                record.completedAtMs = source.completedAtMs;
                (void)database_.upsertMaintenanceRecord(record);
            }

            refreshEnergyTable();
            refreshMaintenancePanel(workerMaintenanceSnapshot_);
        }

        refreshDispatcherPanel();

        bool allWorkersReported = true;

        for (bool seen : workerTelemetrySeen_)
        {
            if (!seen)
            {
                allWorkersReported = false;
                break;
            }
        }

        if (allWorkersReported)
        {
            const std::array<bool, config::kElevatorCount>
                faultFlags = {false, false, false};

            shaftWidget_->setSnapshots(
                workerSnapshots_, faultFlags);

            refreshTelemetryTable(workerSnapshots_);
        }
    }

} // namespace elevator::gui
