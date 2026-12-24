#include "signals/SignalHandler.h"
#include <QApplication>
#include <QTimer>
#include <cstring>
#include <iostream>

#include "gui/MainWindow.h"
#undef signals

int main(int argc, char* argv[]) {
    elevator::signals::SignalHandler::installHandlers();

    bool headlessSmokeTest = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless-check") == 0) {
            headlessSmokeTest = true;
        }
    }

    if (headlessSmokeTest && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }

    QApplication app(argc, argv);
    app.setApplicationName("B2-ElevatorControlSystem");

    elevator::gui::MainWindow window("data/elevator_system.db");
    window.show();
    QTimer shutdownTimer;
    QObject::connect(&shutdownTimer, &QTimer::timeout, &app, [&app]{
        if (elevator::signals::SignalHandler::isShutdownRequested()) app.quit();
    });
    shutdownTimer.start(50);

    if (headlessSmokeTest) {
        window.triggerHallCall(4, elevator::Direction::UP, 3);
        window.stepSimulationTick();
        QTimer::singleShot(250, &app, &QApplication::quit);
        const int rc = app.exec();
        std::cout << "Qt6 GUI headless verification completed cleanly (exit=" << rc << ").\n";
        return rc;
    }

    return app.exec();
}
