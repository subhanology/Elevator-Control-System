#include "signals/CarSignals.h"
#include <csignal>
#include <initializer_list>
namespace {
volatile sig_atomic_t shutdownRequested = 0, emergencyStop = 0, recall = 0;
void handleCarSignal(int sig) {
    if (sig == SIGINT || sig == SIGTERM) shutdownRequested = 1;
    else if (sig == SIGUSR1) emergencyStop = 1;
    else if (sig == SIGRTMIN) recall = 1;
}
}
namespace elevator::car_controller {
bool CarSignals::install() {
    struct sigaction action{};
    action.sa_handler = handleCarSignal;
    sigemptyset(&action.sa_mask);
    for (int sig : {SIGINT, SIGTERM, SIGUSR1, SIGRTMIN})
        if (sigaction(sig, &action, nullptr) != 0) return false;
    return true;
}
bool CarSignals::isShutdownRequested() { return shutdownRequested != 0; }
bool CarSignals::consumeUsr1() { if (!emergencyStop) return false; emergencyStop = 0; return true; }
bool CarSignals::consumeRealtimeRecall() { if (!recall) return false; recall = 0; return true; }
int CarSignals::recallSignal() { return SIGRTMIN; }
}
