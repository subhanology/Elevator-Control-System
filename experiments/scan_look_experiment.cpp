
#include <array>
#include <algorithm>
#include <random>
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

    // Equal paired workloads with seeded randomized floors and initial direction.
    constexpr int repetitions = 40;
    std::mt19937 rng(242731);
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
        double wait[2]{}, distance[2]{}, movement[2]{};
        for (int run = 0; run < repetitions; ++run) {
            int initial = std::uniform_int_distribution<int>(1, 10)(rng);
            Direction direction = run % 2 ? Direction::UP : Direction::DOWN;
            std::vector<int> requests;
            for (int floor = 1; floor <= 10; ++floor)
                if (floor != initial) requests.push_back(floor);
            std::shuffle(requests.begin(), requests.end(), rng);
            requests.resize(stopCount);
            for (int i = 0; i < 2; ++i) {
                const auto result = StopScheduler::evaluateWorkload(algorithms[i], initial, direction, requests);
                if (result.completedStops != static_cast<uint64_t>(stopCount)) return 2;
                wait[i] += result.averageWaitingTimeMs;
                distance[i] += result.totalTravelDistance;
                movement[i] += result.totalMovementTimeMs;
            }
        }
        for (int i = 0; i < 2; ++i) {
            csv << (i == 0 ? "SCAN" : "LOOK") << ',' << stopCount << ','
                << wait[i]/repetitions << ',' << distance[i]/repetitions << ','
                << movement[i]/repetitions << ',' << stopCount << '\n';
        }
    }

    csv.close();

    std::cout << "\nExperiment completed successfully.\n";
    std::cout << "CSV saved to: " << outputPath << '\n';

    return 0;
}
