#pragma once
#include <QWidget>
#include <QComboBox>
#include <QPushButton>
#include <QTableWidget>
#include <array>
#include <cstdint>
namespace elevator::car_controller {
class CarControllerPanel : public QWidget {
public:
    explicit CarControllerPanel(QWidget* parent);
    QComboBox *carSelector, *algorithmSelector;
    QPushButton *boardButton, *alightButton, *stopButton, *resumeButton;
    std::array<QPushButton*, 10> floorButtons{};
    QTableWidget* telemetryTable;
    void showWorker(int row, int pid, uint64_t movementStack, uint64_t doorStack);
};
}
