#include <QApplication>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>

#include "common/Types.h"
#include "gui/MainWindow.h"

using namespace elevator;
using namespace elevator::gui;

int main(int argc, char *argv[])
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }

    QApplication app(argc, argv);

    const std::string dbPath =
        "/tmp/b2_phase9_gui_" + std::to_string(::getpid()) + ".db";
    std::error_code ec;
    std::filesystem::remove(dbPath, ec);
    std::filesystem::remove(dbPath + "-wal", ec);
    std::filesystem::remove(dbPath + "-shm", ec);

    {
        MainWindow window(dbPath);
        window.show();
        assert(window.findChild<QWidget*>("carPanel"));
        assert(window.findChild<QWidget*>("dispatcherPanel"));
        assert(window.findChild<QWidget*>("energyPanel"));
        app.processEvents();

        // 1. Submit hall calls & cabin destination via GUI actions
        window.triggerHallCall(5, Direction::UP, 4);
        window.triggerHallCall(8, Direction::DOWN, 3);
        window.triggerCabinDestination('A', 7);

        // 2. Inject simulated fault on Elevator B, then resolve it
        window.triggerFaultSimulation('B', FaultType::DOOR_MALFUNCTION);
        window.stepSimulationTick();
        app.processEvents();

        window.triggerResolveLatestFault();

        // 3. Allow asynchronous worker IPC and persistence to settle.
        // A fixed 18-tick delay is timing-sensitive on slower machines.
        auto stats = window.currentDispatcherStats();
        auto dbCounts = window.currentDatabaseCounts();
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::seconds(5);

        while (std::chrono::steady_clock::now() < deadline)
        {
            window.stepSimulationTick();
            app.processEvents();

            stats = window.currentDispatcherStats();
            dbCounts = window.currentDatabaseCounts();

            if (stats.totalReceived == 2 &&
                dbCounts.hallRequests == 2 &&
                dbCounts.cabinRequests == 1 &&
                window.workerTelemetrySeen()[0] &&
                window.workerTelemetrySeen()[1] &&
                window.workerTelemetrySeen()[2])
            {
                break;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }

        assert(stats.totalReceived == 2);
        assert(dbCounts.hallRequests == 2);
        assert(dbCounts.cabinRequests == 1);
        const auto telemetrySeen = window.workerTelemetrySeen();
        assert(telemetrySeen[0] && telemetrySeen[1] && telemetrySeen[2]);

        // 4. Test Emergency Recall toggle
        window.triggerEmergencyRecall(true);
        window.stepSimulationTick();
        window.triggerEmergencyRecall(false);
        app.processEvents();
    }

    std::filesystem::remove(dbPath, ec);
    std::filesystem::remove(dbPath + "-wal", ec);
    std::filesystem::remove(dbPath + "-shm", ec);

    std::cout << "[PASS] testQt6MainWindowAndEndToEndControls\n";
    std::cout << "\nAll Phase 9 Qt6 GUI integration tests passed!\n";
    return 0;
}
