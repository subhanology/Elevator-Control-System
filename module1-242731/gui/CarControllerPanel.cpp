#include "gui/CarControllerPanel.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
namespace elevator::car_controller {
CarControllerPanel::CarControllerPanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    auto* controls = new QHBoxLayout;
    carSelector = new QComboBox(this);
    carSelector->addItems({"Elevator A", "Elevator B", "Elevator C"});
    controls->addWidget(carSelector);
    boardButton = new QPushButton("Board +1", this);
    alightButton = new QPushButton("Alight -1", this);
    controls->addWidget(boardButton);
    controls->addWidget(alightButton);
    layout->addLayout(controls);
    auto* floors = new QGridLayout;
    for (int i=0; i<10; ++i) {
        floorButtons[i] = new QPushButton(QString("Floor %1").arg(i+1), this);
        floors->addWidget(floorButtons[i], i/5, i%5);
    }
    layout->addLayout(floors);
    auto* settings = new QHBoxLayout;
    algorithmSelector = new QComboBox(this);
    algorithmSelector->addItems({"LOOK", "SCAN"});
    stopButton = new QPushButton("Emergency stop", this);
    resumeButton = new QPushButton("Clear stop", this);
    settings->addWidget(algorithmSelector);
    settings->addWidget(stopButton);
    settings->addWidget(resumeButton);
    layout->addLayout(settings);
    telemetryTable = new QTableWidget(3, 13, this);
    telemetryTable->setHorizontalHeaderLabels({"Car","Floor","Dir","State","Doors","Load",
        "Distance / Trips","Assigned Stops","Recall Progress","Algorithm","Worker PID","Movement stack (B)","Door stack (B)"});
    telemetryTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    telemetryTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(telemetryTable);
}
void CarControllerPanel::showWorker(int row, int pid, uint64_t movementStack, uint64_t doorStack) {
    telemetryTable->setItem(row, 10, new QTableWidgetItem(pid > 0 ? QString::number(pid) : "Unavailable"));
    telemetryTable->setItem(row, 11, new QTableWidgetItem(QString::number(static_cast<qulonglong>(movementStack))));
    telemetryTable->setItem(row, 12, new QTableWidgetItem(QString::number(static_cast<qulonglong>(doorStack))));
}
}
