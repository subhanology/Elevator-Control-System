#pragma once

#include <QWidget>
#include <array>

#include "common/Config.h"
#include "common/ElevatorState.h"

namespace elevator::gui {

class ElevatorShaftWidget : public QWidget {
    Q_OBJECT

public:
    explicit ElevatorShaftWidget(QWidget* parent = nullptr);

    void setSnapshots(const std::array<ElevatorSnapshot, config::kElevatorCount>& snapshots,
                      const std::array<bool, config::kElevatorCount>& faultRestricted);

    QSize minimumSizeHint() const override { return QSize(460, 520); }
    QSize sizeHint() const override { return QSize(540, 600); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::array<ElevatorSnapshot, config::kElevatorCount> snapshots_{};
    std::array<bool, config::kElevatorCount> faultRestricted_{false, false, false};
};

}  // namespace elevator::gui
