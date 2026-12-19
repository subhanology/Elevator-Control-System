#include "gui/ElevatorShaftWidget.h"

#include <QFont>
#include <QPainter>
#include <QPen>
#include <QRect>
#include <QString>

namespace elevator::gui {

ElevatorShaftWidget::ElevatorShaftWidget(QWidget* parent)
    : QWidget(parent) {
    for (std::size_t i = 0; i < config::kElevatorCount; ++i) {
        snapshots_[i].elevatorId = config::kElevatorIds[i];
        snapshots_[i].currentFloor = config::kMinFloor;
        snapshots_[i].maxCapacity = config::kDefaultMaxCapacity;
        snapshots_[i].available = true;
    }
    setAutoFillBackground(true);
}

void ElevatorShaftWidget::setSnapshots(
    const std::array<ElevatorSnapshot, config::kElevatorCount>& snapshots,
    const std::array<bool, config::kElevatorCount>& faultRestricted) {
    snapshots_ = snapshots;
    faultRestricted_ = faultRestricted;
    update();
}

void ElevatorShaftWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const int w = width();
    const int h = height();

    // Background
    p.fillRect(rect(), QColor(24, 28, 36));

    const int marginLeft = 72;
    const int marginRight = 24;
    const int marginTop = 44;
    const int marginBottom = 24;

    const int shaftAreaW = w - marginLeft - marginRight;
    const int shaftAreaH = h - marginTop - marginBottom;
    if (shaftAreaW <= 60 || shaftAreaH <= 100) {
        return;
    }

    const int numFloors = config::kMaxFloor - config::kMinFloor + 1;
    const double floorH = static_cast<double>(shaftAreaH) / static_cast<double>(numFloors);
    const int colCount = static_cast<int>(config::kElevatorCount);
    const double shaftSpacing = 18.0;
    const double shaftW = (static_cast<double>(shaftAreaW) - shaftSpacing * (colCount - 1)) /
                          static_cast<double>(colCount);

    QFont headerFont = p.font();
    headerFont.setBold(true);
    headerFont.setPointSize(10);
    p.setFont(headerFont);

    // Draw column headers (Elevator A, B, C) and shaft lanes
    for (int c = 0; c < colCount; ++c) {
        const double sx = marginLeft + c * (shaftW + shaftSpacing);
        const QRect headerRect(static_cast<int>(sx), 8, static_cast<int>(shaftW), 28);
        p.setPen(QColor(225, 232, 240));
        p.drawText(headerRect, Qt::AlignCenter,
                   QString("Elevator %1").arg(QChar(config::kElevatorIds[c])));

        const QRect shaftRect(static_cast<int>(sx), marginTop,
                              static_cast<int>(shaftW), shaftAreaH);
        p.fillRect(shaftRect, QColor(34, 40, 52));
        p.setPen(QPen(QColor(71, 85, 105), 1));
        p.drawRect(shaftRect);
    }

    // Draw horizontal floor guide lines and floor labels (Floor 10 at top -> Floor 1 at bottom)
    QFont floorFont = p.font();
    floorFont.setBold(false);
    floorFont.setPointSize(9);
    p.setFont(floorFont);

    for (int f = config::kMinFloor; f <= config::kMaxFloor; ++f) {
        const int rowFromTop = config::kMaxFloor - f;
        const int fy = marginTop + static_cast<int>(rowFromTop * floorH);
        const int fh = static_cast<int>(floorH);

        p.setPen(QPen(QColor(51, 65, 85), 1, Qt::DashLine));
        p.drawLine(marginLeft - 8, fy, w - marginRight, fy);

        p.setPen(QColor(148, 163, 184));
        p.drawText(QRect(8, fy, marginLeft - 16, fh),
                   Qt::AlignVCenter | Qt::AlignRight,
                   QString("Floor %1").arg(f));
    }
    p.setPen(QPen(QColor(51, 65, 85), 1));
    p.drawLine(marginLeft - 8, marginTop + shaftAreaH, w - marginRight, marginTop + shaftAreaH);

    // Draw each elevator car at its current floor
    for (int c = 0; c < colCount; ++c) {
        const auto& snap = snapshots_[c];
        const int clampedFloor = (snap.currentFloor < config::kMinFloor)
                                     ? config::kMinFloor
                                     : (snap.currentFloor > config::kMaxFloor
                                            ? config::kMaxFloor
                                            : snap.currentFloor);

        const int rowFromTop = config::kMaxFloor - clampedFloor;
        const double sx = marginLeft + c * (shaftW + shaftSpacing);
        const double sy = marginTop + rowFromTop * floorH;

        const QRect carRect(static_cast<int>(sx + 6),
                            static_cast<int>(sy + 4),
                            static_cast<int>(shaftW - 12),
                            static_cast<int>(floorH - 8));

        QColor carFill(37, 99, 235);  // Active blue
        QColor carBorder(147, 197, 253);
        if (snap.emergencyRecallActive ||
            snap.state == ElevatorOperationalState::EMERGENCY_RECALL) {
            carFill = QColor(220, 38, 38);  // Emergency red
            carBorder = QColor(254, 202, 202);
        } else if (faultRestricted_[c] || !snap.available ||
                   snap.state == ElevatorOperationalState::OUT_OF_SERVICE) {
            carFill = QColor(217, 119, 6);  // Fault / maintenance amber
            carBorder = QColor(253, 230, 138);
        } else if (snap.doorStatus == DoorStatus::OPEN ||
                   snap.doorStatus == DoorStatus::OPENING) {
            carFill = QColor(22, 163, 74);  // Doors open green
            carBorder = QColor(187, 247, 208);
        } else if (snap.state == ElevatorOperationalState::IDLE) {
            carFill = QColor(51, 65, 85);   // Idle slate
            carBorder = QColor(148, 163, 184);
        }

        p.setBrush(carFill);
        p.setPen(QPen(carBorder, 2));
        p.drawRoundedRect(carRect, 6, 6);

        // Direction arrow + car ID + occupancy
        QString arrow = "•";
        if (snap.currentDirection == Direction::UP) {
            arrow = "▲";
        } else if (snap.currentDirection == Direction::DOWN) {
            arrow = "▼";
        }

        QFont carFont = p.font();
        carFont.setBold(true);
        carFont.setPointSize(8);
        p.setFont(carFont);
        p.setPen(Qt::white);

        const QString line1 = QString("%1 %2  F%3  [%4/%5]")
                                  .arg(QChar(snap.elevatorId))
                                  .arg(arrow)
                                  .arg(clampedFloor)
                                  .arg(snap.occupancy)
                                  .arg(snap.maxCapacity);
        const QString line2 = QString("%1 | %2")
                                  .arg(toString(snap.state))
                                  .arg(toString(snap.doorStatus));

        p.drawText(carRect.adjusted(4, 2, -4, -carRect.height() / 2),
                   Qt::AlignCenter, line1);
        p.drawText(carRect.adjusted(4, carRect.height() / 2, -4, -2),
                   Qt::AlignCenter, line2);
    }
}

}  // namespace elevator::gui
