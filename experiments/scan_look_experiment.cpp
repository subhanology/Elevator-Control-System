
#include <array>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "car_controller/StopScheduler.h"
#include "common/Types.h"

using namespace elevator;
using namespace elevator::car_controller;

int main(int argc, char* argv[])
{
    const std::string outputPath =
        (argc > 1) ? argv[1] : "results/scan_look_results.csv";

    std::filesystem::create_directories(
        std::filesystem::path(outputPath).parent_path());

    // Same request sequence and order for both algorithms.
    // Starting at floor 5, the first request at floor 8 establishes UP.
    const std::vector<int> workload = {
        8, 2, 9, 3, 7, 1, 6, 4
    };

    const std::array<int, 4> workloadSizes = {
        2, 4, 6, 8
    };

    const std::array<SchedulingAlgorithm, 2> algorithms = {
        SchedulingAlgorithm::SCAN,
        SchedulingAlgorithm::LOOK
    };

    std::ofstream csv(outputPath);

    if (!csv.is_open())
    {
        std::cerr << "ERROR: Could not create CSV: "
                  << outputPath << '\n';
        return 1;
    }

    csv << "algorithm,stop_count,average_wait_ms,"
           "total_travel_distance,total_movement_time_ms,"
           "completed_stops\n";

    csv << std::fixed << std::setprecision(2);

    for (int stopCount : workloadSizes)
    {
        std::vector<int> requests(
            workload.begin(),
            workload.begin() + stopCount);

        for (SchedulingAlgorithm algorithm : algorithms)
        {
            const auto result = StopScheduler::evaluateWorkload(
                algorithm,
                5,
                Direction::UP,
                requests);

            if (result.completedStops !=
                static_cast<uint64_t>(stopCount))
            {
                std::cerr
                    << "ERROR: Incomplete workload for stop count "
                    << stopCount << '\n';
                return 2;
            }

            const std::string algorithmName =
                (algorithm == SchedulingAlgorithm::SCAN)
                    ? "SCAN"
                    : "LOOK";

            csv << algorithmName << ','
                << stopCount << ','
                << result.averageWaitingTimeMs << ','
                << result.totalTravelDistance << ','
                << result.totalMovementTimeMs << ','
                << result.completedStops << '\n';

            std::cout
                << algorithmName
                << " | Stops: " << stopCount
                << " | Average wait: "
                << result.averageWaitingTimeMs << " ms"
                << " | Distance: "
                << result.totalTravelDistance << " floors"
                << " | Completed: "
                << result.completedStops
                << '\n';
        }
    }

    csv.close();

    std::cout << "\nExperiment completed successfully.\n";
    std::cout << "CSV saved to: " << outputPath << '\n';

    return 0;
}
