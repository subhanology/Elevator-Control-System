
#include "energy_maintenance/MaintenanceManager.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace elevator::energy_maintenance;
using Clock = std::chrono::steady_clock;

static constexpr int REPEATS = 30;

struct BenchmarkResult {
    int taskCount = 0;
    double bankerBatchTimeUs = 0.0;
    double deadlockDetectionTimeUs = 0.0;
    double deniedRequests = 0.0;
    double deadlockDetectedRuns = 0.0;
    double deadlockedTasks = 0.0;
};

static BenchmarkResult runBenchmark(int taskCount) {
    BenchmarkResult result;
    result.taskCount = taskCount;

    double bankerTimeTotal = 0.0;
    double detectorTimeTotal = 0.0;
    int deniedTotal = 0;
    int detectedTotal = 0;
    int blockedTotal = 0;

    for (int repeat = 0; repeat < REPEATS; ++repeat) {
        MaintenanceManager manager;

        std::vector<std::string> labels;
        std::vector<ResourceVector> maximum;
        std::vector<ResourceVector> allocation;
        std::vector<ResourceVector> requests;

        ResourceVector totalResources{0, 0, 0};

        // Every task holds one resource and requests the next resource type.
        // All tasks share the same resource pool.
        for (int i = 0; i < taskCount; ++i) {
            const std::size_t heldType =
                static_cast<std::size_t>(i % 3);

            const std::size_t requestedType =
                (heldType + 1) % 3;

            ResourceVector held{0, 0, 0};
            ResourceVector request{0, 0, 0};

            held[heldType] = 1;
            request[requestedType] = 1;

            ResourceVector maxDemand = held;
            maxDemand[requestedType] += 1;

            labels.push_back(
                "MaintenanceTask-" + std::to_string(i));

            allocation.push_back(held);
            maximum.push_back(maxDemand);
            requests.push_back(request);

            totalResources[heldType] += 1;
        }

        // Configure ONE shared manager for all maintenance tasks.
        // Total resources equal initial allocations, so initially
        // no free resource units exist.
        if (!manager.configureResourcePool(
                totalResources,
                labels,
                maximum,
                allocation)) {
            std::cerr << "Failed to configure shared resource pool.\n";
            std::exit(EXIT_FAILURE);
        }

        // -----------------------------------------------------
        // Experiment 1: Concurrent Banker requests
        // -----------------------------------------------------

        std::atomic<bool> start{false};

        std::vector<std::thread> workers;
        std::vector<BankerDecisionResult> decisions(
            static_cast<std::size_t>(taskCount));

        workers.reserve(static_cast<std::size_t>(taskCount));

        const auto bankerStart = Clock::now();

        for (int i = 0; i < taskCount; ++i) {
            workers.emplace_back([&, i]() {
                while (!start.load(std::memory_order_acquire)) {
                    std::this_thread::yield();
                }

                decisions[static_cast<std::size_t>(i)] =
                    manager.requestMaintenanceResources(
                        static_cast<std::size_t>(i),
                        requests[static_cast<std::size_t>(i)]);
            });
        }

        // Release all request threads together.
        start.store(true, std::memory_order_release);

        for (auto& worker : workers) {
            worker.join();
        }

        const auto bankerEnd = Clock::now();

        bankerTimeTotal +=
            std::chrono::duration<double, std::micro>(
                bankerEnd - bankerStart).count();

        for (const auto& decision : decisions) {
            if (!decision.granted) {
                ++deniedTotal;
            }
        }

        // -----------------------------------------------------
        // Experiment 2: Deadlock detection on the SAME workload
        // -----------------------------------------------------

        const ResourceVector available{0, 0, 0};

        const auto detectorStart = Clock::now();

        const auto detection = manager.runDeadlockDetection(
            available,
            labels,
            allocation,
            requests);

        const auto detectorEnd = Clock::now();

        detectorTimeTotal +=
            std::chrono::duration<double, std::micro>(
                detectorEnd - detectorStart).count();

        if (detection.deadlockDetected) {
            ++detectedTotal;

            blockedTotal +=
                static_cast<int>(
                    detection.blockedTaskIndices.size());
        }
    }

    const double repeats = static_cast<double>(REPEATS);

    result.bankerBatchTimeUs = bankerTimeTotal / repeats;
    result.deadlockDetectionTimeUs = detectorTimeTotal / repeats;
    result.deniedRequests =
        static_cast<double>(deniedTotal) / repeats;
    result.deadlockDetectedRuns =
        static_cast<double>(detectedTotal) / repeats;
    result.deadlockedTasks =
        static_cast<double>(blockedTotal) / repeats;

    return result;
}

int main() {
    std::filesystem::create_directories("results");

    std::ofstream csv("results/ahmad_resource_results.csv");

    if (!csv.is_open()) {
        std::cerr << "Cannot create results/ahmad_resource_results.csv\n";
        return EXIT_FAILURE;
    }

    csv << "concurrent_tasks,"
           "banker_batch_time_us,"
           "deadlock_detection_time_us,"
           "banker_denied_requests,"
           "deadlock_detected_runs,"
           "deadlocked_tasks\n";

    std::cout
        << "\nAhmad - Shared Concurrent Maintenance Resource Experiment\n"
        << "One shared resource pool | Repeats: "
        << REPEATS << "\n\n";

    const std::vector<int> workloads = {
        3, 5, 8, 10, 15, 20, 25, 30
    };

    for (const int workload : workloads) {
        const BenchmarkResult r = runBenchmark(workload);

        csv << r.taskCount << ","
            << r.bankerBatchTimeUs << ","
            << r.deadlockDetectionTimeUs << ","
            << r.deniedRequests << ","
            << r.deadlockDetectedRuns << ","
            << r.deadlockedTasks << "\n";

        std::cout
            << "Tasks: " << r.taskCount
            << " | Banker batch: "
            << r.bankerBatchTimeUs << " us"
            << " | Deadlock detection: "
            << r.deadlockDetectionTimeUs << " us"
            << " | Denied requests: "
            << r.deniedRequests
            << " | Deadlock detected runs: "
            << r.deadlockDetectedRuns
            << " | Blocked tasks: "
            << r.deadlockedTasks
            << "\n";
    }

    csv.close();

    std::cout
        << "\nCSV saved: results/ahmad_resource_results.csv\n";

    return EXIT_SUCCESS;
}
