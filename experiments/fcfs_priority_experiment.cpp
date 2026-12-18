
#include <array>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "common/Types.h"
#include "dispatcher/Dispatcher.h"

using namespace elevator;
using namespace elevator::dispatcher;

int main(int argc, char* argv[])
{
    const std::string outputPath =
        (argc > 1) ? argv[1] : "results/fcfs_priority_results.csv";

    const std::filesystem::path parentPath =
        std::filesystem::path(outputPath).parent_path();

    if (!parentPath.empty()) {
        std::filesystem::create_directories(parentPath);
    }

    // X represents the number of hall calls arriving simultaneously.
    const std::array<int, 8> simultaneousCallCounts = {
        2, 4, 6, 8, 10, 12, 15, 20
    };

    // Both algorithms receive exactly the same workload.
    // Each scenario contains four waves of simultaneous requests.
    // Waves arrive 500 ms apart, allowing requests to overlap
    // when the dispatcher has a backlog.
    constexpr int numberOfWaves = 4;
    constexpr uint64_t waveIntervalMs = 500;
    constexpr uint64_t dispatchIntervalMs = 250;
    constexpr uint64_t agingIntervalMs = 1000;

    const std::array<SchedulingAlgorithm, 2> algorithms = {
        SchedulingAlgorithm::FCFS,
        SchedulingAlgorithm::PRIORITY
    };

    std::ofstream csv(outputPath);

    if (!csv.is_open()) {
        std::cerr << "ERROR: Could not create CSV: "
                  << outputPath << '\n';
        return 1;
    }

    csv << "algorithm,simultaneous_hall_calls,total_requests,"
           "average_request_to_assignment_ms,"
           "max_waiting_time_ms,completed_requests\n";

    csv << std::fixed << std::setprecision(2);

    for (int callCount : simultaneousCallCounts) {

        std::vector<DispatchBenchmarkInput> workload;
        workload.reserve(callCount * numberOfWaves);

        for (int wave = 0; wave < numberOfWaves; ++wave) {

            const uint64_t arrivalTime =
                1000 + static_cast<uint64_t>(wave) * waveIntervalMs;

            for (int i = 0; i < callCount; ++i) {

                // Keep floors and directions valid for the 10-floor building.
                const int floor = 2 + ((i + wave) % 8);

                const Direction direction =
                    (floor == 9)
                        ? Direction::DOWN
                        : ((floor == 2)
                            ? Direction::UP
                            : ((i % 2 == 0)
                                ? Direction::UP
                                : Direction::DOWN));

                // Deterministic but varied priorities.
                const int priority = 1 + ((i * 3 + wave) % 5);

                workload.push_back({
                    floor,
                    direction,
                    priority,
                    arrivalTime
                });
            }
        }

        for (SchedulingAlgorithm algorithm : algorithms) {

            const auto result = Dispatcher::evaluateAlgorithmWorkload(
                algorithm,
                agingIntervalMs,
                workload,
                dispatchIntervalMs
            );

            const std::size_t expectedRequests = workload.size();

            // Do not record incomplete experiments as valid results.
            if (result.totalReceived != expectedRequests ||
                result.completedCount != expectedRequests ||
                result.pendingCount != 0) {

                std::cerr
                    << "ERROR: Incomplete workload."
                    << " Simultaneous calls: " << callCount
                    << ", completed: " << result.completedCount
                    << ", expected: " << expectedRequests
                    << ", pending: " << result.pendingCount
                    << '\n';

                return 2;
            }

            const std::string algorithmName =
                (algorithm == SchedulingAlgorithm::FCFS)
                    ? "FCFS"
                    : "Priority";

            csv << algorithmName << ','
                << callCount << ','
                << expectedRequests << ','
                << result.averageWaitingTimeMs << ','
                << result.maxWaitingTimeMs << ','
                << result.completedCount << '\n';

            std::cout
                << algorithmName
                << " | Simultaneous calls: " << callCount
                << " | Total requests: " << expectedRequests
                << " | Average request-to-assignment: "
                << result.averageWaitingTimeMs << " ms"
                << " | Max wait: "
                << result.maxWaitingTimeMs << " ms"
                << " | Completed: "
                << result.completedCount
                << '\n';
        }

        std::cout << "------------------------------------------\n";
    }

    csv.close();

    std::cout << "\nFCFS vs Priority experiment completed.\n";
    std::cout << "CSV saved to: " << outputPath << '\n';

    return 0;
}
