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

    void MainWindow::buildDispatcherPanel(QTabWidget *rightTabs)
    {
        // --- Tab 1: Operations & Controls ---
        auto *opsTab = new QWidget(rightTabs);
        opsTab->setObjectName("dispatcherPanel");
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

        auto *schedGroup = new QGroupBox("Dispatcher and Emergency Recall", opsTab);
        auto *schedLayout = new QHBoxLayout(schedGroup);
        dispAlgoCombo_ = new QComboBox(schedGroup);
        dispAlgoCombo_->addItems({"PRIORITY + Aging", "FCFS"});
        schedLayout->addWidget(dispAlgoCombo_);
        emergencyRecallCheck_ = new QCheckBox("EMERGENCY RECALL (Floor 1)", schedGroup);
        schedLayout->addWidget(emergencyRecallCheck_);
        opsLayout->addWidget(schedGroup);
        connect(dispAlgoCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, &MainWindow::onDispAlgoChanged);
        connect(emergencyRecallCheck_, &QCheckBox::toggled,
                this, &MainWindow::onEmergencyRecallToggled);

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

        rightTabs->addTab(opsTab, "Dispatcher");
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
}
