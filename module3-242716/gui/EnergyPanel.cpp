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

    void MainWindow::buildEnergyPanel(QTabWidget *rightTabs)
    {
        // --- Tab 2: Energy, Maintenance & OS Resource Algorithms ---
        auto *maintTab = new QWidget(rightTabs);
        maintTab->setObjectName("energyPanel");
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
            "Banker's Pool: {2 Technicians, 2 Service Bays, 2 Spare-Part Kits} | Ready", osGroup);
        osAlgoResultLabel_->setWordWrap(true);
        osVBox->addWidget(osAlgoResultLabel_);
        maintLayout->addWidget(osGroup);

        connect(bankerBtn, &QPushButton::clicked, this, &MainWindow::onTestBankerSafeRequest);
        connect(deadlockBtn, &QPushButton::clicked, this, &MainWindow::onTestDeadlockDetection);

        energyTable_ = new QTableWidget(3, 7, maintTab);

        energyTable_->setHorizontalHeaderLabels(
            {"Elevator",
             "Total Energy (kWh)",
             "Moving Energy (kWh)",
             "Idle Energy (kWh)",
             "Floors Travelled",
             "Operating Cycles", "Door energy (kWh)"});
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
             "Restricted", "Description", "Resource status"});
        maintenanceHistoryTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        maintenanceHistoryTable_->horizontalHeader()->setStretchLastSection(true);
        maintenanceHistoryTable_->verticalHeader()->setVisible(false);
        maintenanceHistoryTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        maintenanceHistoryTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        maintLayout->addWidget(maintenanceHistoryTable_);

        rightTabs->addTab(maintTab, "Energy & Maintenance");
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
            energyTable_->setItem(r, 6, new QTableWidgetItem(QString::number(m.doorKwh, 'f', 4)));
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
                maintenanceHistoryTable_->setItem(r, 4, new QTableWidgetItem(record.resolved ? QString("Resolved") : QString::fromLocal8Bit(record.technician)));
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
}
