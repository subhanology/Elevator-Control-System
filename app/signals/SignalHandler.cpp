#include "signals/SignalHandler.h"

#include <cstring>

namespace {

volatile sig_atomic_t gShutdownRequested = 0;
volatile sig_atomic_t gLastTerminationSignal = 0;
volatile sig_atomic_t gUsr1Flag = 0;
volatile sig_atomic_t gUsr2Flag = 0;
volatile sig_atomic_t gAlrmFlag = 0;
volatile sig_atomic_t gRealtimeRecallFlag = 0;

extern "C" void elevatorPosixSignalHandler(int signum) {
    if (signum == SIGINT || signum == SIGTERM) {
        gShutdownRequested = 1;
        gLastTerminationSignal = signum;
    } else if (signum == SIGUSR1) {
        gUsr1Flag = 1;
    } else if (signum == SIGUSR2) {
        gUsr2Flag = 1;
    } else if (signum == SIGALRM) {
        gAlrmFlag = 1;
    } else if (signum == SIGRTMIN) {
        gRealtimeRecallFlag = 1;
    }
}

}  // namespace

namespace elevator::signals {

bool SignalHandler::installHandlers() {
    struct sigaction sa;
    std::memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sa.sa_handler = &elevatorPosixSignalHandler;

    if (sigaction(SIGINT, &sa, nullptr) != 0) return false;
    if (sigaction(SIGTERM, &sa, nullptr) != 0) return false;
    if (sigaction(SIGUSR1, &sa, nullptr) != 0) return false;
    if (sigaction(SIGUSR2, &sa, nullptr) != 0) return false;
    if (sigaction(SIGALRM, &sa, nullptr) != 0) return false;
    if (sigaction(SIGRTMIN, &sa, nullptr) != 0) return false;

    struct sigaction ignoreSa;
    std::memset(&ignoreSa, 0, sizeof(ignoreSa));
    sigemptyset(&ignoreSa.sa_mask);
    ignoreSa.sa_handler = SIG_IGN;
    if (sigaction(SIGPIPE, &ignoreSa, nullptr) != 0) return false;

    return true;
}

bool SignalHandler::isShutdownRequested() noexcept {
    return gShutdownRequested != 0;
}

int SignalHandler::lastTerminationSignal() noexcept {
    return static_cast<int>(gLastTerminationSignal);
}

bool SignalHandler::consumeUsr1() noexcept {
    if (gUsr1Flag != 0) {
        gUsr1Flag = 0;
        return true;
    }
    return false;
}

bool SignalHandler::consumeUsr2() noexcept {
    if (gUsr2Flag != 0) {
        gUsr2Flag = 0;
        return true;
    }
    return false;
}

bool SignalHandler::consumeAlrm() noexcept {
    if (gAlrmFlag != 0) {
        gAlrmFlag = 0;
    gRealtimeRecallFlag = 0;
        return true;
    }
    return false;
}

bool SignalHandler::consumeRealtimeRecall() noexcept {
    if (gRealtimeRecallFlag != 0) {
        gRealtimeRecallFlag = 0;
        return true;
    }
    return false;
}

int SignalHandler::recallSignal() noexcept { return SIGRTMIN; }

void SignalHandler::requestShutdownProgrammatically(int signum) noexcept {
    gShutdownRequested = 1;
    gLastTerminationSignal = signum;
}

void SignalHandler::resetFlags() noexcept {
    gShutdownRequested = 0;
    gLastTerminationSignal = 0;
    gUsr1Flag = 0;
    gUsr2Flag = 0;
    gAlrmFlag = 0;
    gRealtimeRecallFlag = 0;
}

}  // namespace elevator::signals
