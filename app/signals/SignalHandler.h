#pragma once

#include <csignal>

namespace elevator::signals {

class SignalHandler {
public:
    static bool installHandlers();

    static bool isShutdownRequested() noexcept;
    static int lastTerminationSignal() noexcept;

    static bool consumeUsr1() noexcept;
    static bool consumeUsr2() noexcept;
    static bool consumeAlrm() noexcept;
    static bool consumeRealtimeRecall() noexcept;
    static int recallSignal() noexcept;

    static void requestShutdownProgrammatically(int signum = SIGTERM) noexcept;
    static void resetFlags() noexcept;
};

}  // namespace elevator::signals
