#include "dispatcher/Dispatcher.h"
#include <filesystem>
#include <fstream>
#include <random>
using namespace elevator;
using namespace elevator::dispatcher;
int main(int argc, char** argv) {
    std::filesystem::create_directories("results");
    std::ofstream out(argc>1 ? argv[1] : "results/fcfs_priority_results.csv");
    out << "algorithm,calls,mean_ms,urgent_mean_ms,normal_mean_ms,completed\n";
    for (int n : {2,4,6,8,10,12,16,20}) {
        for (auto policy : {SchedulingAlgorithm::FCFS, SchedulingAlgorithm::PRIORITY}) {
            std::mt19937 rng(242686+n);
            uint64_t waits[2]{}, counts[2]{};
            for (int trial=0; trial<40; ++trial) {
                Dispatcher queue(policy, 1000);
                int urgent = rng()%n;
                for (int i=0; i<n; ++i) {
                    auto dir = rng()%2 ? Direction::DOWN : Direction::UP;
                    if (queue.submitHallRequest(2+rng()%8, dir, i==urgent ? 5 : 1, nullptr, 100)
                        != ErrorCode::OK) return 2;
                }
                // One assignment slot every 250 simulated ms, starting immediately.
                for (int i=0; i<n; ++i) {
                    auto r = queue.dispatchNext(100+250*i);
                    if (!r || !queue.markRequestCompleted(r->requestId)) return 3;
                    int group = r->priority==5;
                    waits[group] += r->assignmentTimestampMs-r->requestTimestampMs;
                    ++counts[group];
                }
            }
            out << (policy==SchedulingAlgorithm::FCFS ? "FCFS" : "Priority") << ',' << n << ','
                << double(waits[0]+waits[1])/(40*n) << ',' << double(waits[1])/counts[1] << ','
                << double(waits[0])/counts[0] << ',' << counts[0]+counts[1] << '\n';
        }
    }
    return out.good() ? 0 : 1;
}
