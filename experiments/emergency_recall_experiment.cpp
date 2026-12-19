#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "car_controller/Elevator.h"
#include "common/Config.h"

using namespace elevator;
using elevator::car_controller::Elevator;

namespace {
constexpr int kRunsPerScenario = 30;
constexpr uint64_t kMaxTicks = 10000;

struct Result {
    int activeCars = 0;
    int run = 0;
    uint64_t completionMs = 0;
    bool completed = false;
};

Result runScenario(int activeCars, int run) {
    const std::array<int, config::kElevatorCount> starts = {10, 7, 4};
    std::array<Elevator, config::kElevatorCount> cars = {
        Elevator('A', starts[0]), Elevator('B', starts[1]), Elevator('C', starts[2])};

    // Rotate the participating cars across repetitions so 1- and 2-car
    // scenarios do not always select the same starting floors.
    std::vector<std::size_t> activeIndices;
    for (int offset = 0; offset < activeCars; ++offset)
        activeIndices.push_back(static_cast<std::size_t>((run - 1 + offset) %
                                                        static_cast<int>(config::kElevatorCount)));
    for (const auto index : activeIndices)
        cars[index].triggerEmergencyRecall();

    uint64_t ticks = 0;
    auto allComplete = [&]() {
        for (const auto index : activeIndices) {
            const auto snapshot = cars[index].getSnapshot();
            if (snapshot.currentFloor != config::kMinFloor ||
                snapshot.state != ElevatorOperationalState::EMERGENCY_RECALL ||
                snapshot.doorStatus != DoorStatus::CLOSED ||
                !snapshot.emergencyRecallActive)
                return false;
        }
        return true;
    };

    while (!allComplete() && ticks < kMaxTicks) {
        for (const auto index : activeIndices)
            cars[index].tick();
        ++ticks;
    }

    return {activeCars, run,
            ticks * static_cast<uint64_t>(config::kFloorTravelTickMs),
            allComplete()};
}
} // namespace

int main(int argc, char *argv[]) {
    const std::string output = argc > 1 ? argv[1] : "results/emergency_recall_results.csv";
    std::filesystem::create_directories(std::filesystem::path(output).parent_path());
    std::ofstream csv(output);
    if (!csv) {
        std::cerr << "Cannot create output CSV: " << output << '\n';
        return 1;
    }

    csv << "active_cars,run,completion_time_ms,completed\n";
    std::array<double, config::kElevatorCount> totals{};
    std::array<int, config::kElevatorCount> completed{};

    for (int active = 1; active <= static_cast<int>(config::kElevatorCount); ++active) {
        for (int run = 1; run <= kRunsPerScenario; ++run) {
            const Result result = runScenario(active, run);
            csv << result.activeCars << ',' << result.run << ','
                << result.completionMs << ',' << (result.completed ? 1 : 0) << '\n';
            if (!result.completed) {
                std::cerr << "Recall did not complete for " << active << " active cars.\n";
                return 2;
            }
            totals[static_cast<std::size_t>(active - 1)] += result.completionMs;
            ++completed[static_cast<std::size_t>(active - 1)];
        }
    }
    csv.close();

    std::cout << std::fixed << std::setprecision(2)
              << "Emergency Recall completion experiment (mean of " << kRunsPerScenario << " runs)\n";
    for (int active = 1; active <= static_cast<int>(config::kElevatorCount); ++active)
        std::cout << active << " active cars: "
                  << totals[static_cast<std::size_t>(active - 1)] /
                         completed[static_cast<std::size_t>(active - 1)]
                  << " ms mean completion time\n";
    std::cout << "CSV saved: " << output << '\n';
    return 0;
}
