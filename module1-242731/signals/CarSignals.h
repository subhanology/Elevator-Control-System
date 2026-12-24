#pragma once
namespace elevator::car_controller {
class CarSignals {
public:
    static bool install();
    static bool isShutdownRequested();
    static bool consumeUsr1();
    static bool consumeRealtimeRecall();
    static int recallSignal();
};
}
