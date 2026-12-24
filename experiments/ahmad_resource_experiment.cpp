#include "energy_maintenance/MaintenanceManager.h"
#include <chrono>
#include <filesystem>
#include <fstream>
using namespace elevator::energy_maintenance;
using Clock = std::chrono::steady_clock;
int main() {
    std::filesystem::create_directories("results");
    std::ofstream out("results/ahmad_resource_results.csv");
    out<<"jobs,banker_us,detector_us,unsafe_states,deadlocked_states,runs,denied_requests\n";
    // Both analyses use identical held units. Maximum demand can exceed
    // the current request, so an unsafe state need not be deadlocked.
    for(int n : {3,6,9,12,15,18,21,24}) {
        int unsafe=0, dead=0, denied=0;
        double bank=0, detector=0;
        constexpr int runs=300;
        for(int run=0;run<runs;++run) {
            std::vector<std::string> names;
            std::vector<ResourceVector> held(n), maximum(n), pending(n);
            ResourceVector free{}, total{};
            if(run%3==0) free[0]=1;
            total=free;
            for(int i=0;i<n;++i) {
                names.push_back(std::to_string(i));
                ++total[i%3];
                held[i][i%3]=1;
                maximum[i]=held[i];
                maximum[i][(i+1)%3]=1;
                if(run%3!=1 || i!=0) pending[i][(i+1)%3]=1;
            }
            MaintenanceManager manager;
            if(!manager.configureResourcePool(total,names,maximum,held)) return 2;
            const auto start=Clock::now();
            const auto safety=manager.checkResourceSafety();
            const auto mid=Clock::now();
            const auto detection=manager.runDeadlockDetection(free,names,held,pending);
            const auto end=Clock::now();
            bank+=std::chrono::duration<double,std::micro>(mid-start).count();
            detector+=std::chrono::duration<double,std::micro>(end-mid).count();
            unsafe+=!safety.safe;
            dead+=detection.deadlockDetected;
            for(int i=0;i<n;++i)
                if(pending[i][(i+1)%3] && !manager.requestMaintenanceResources(i,pending[i]).granted)
                    ++denied;
        }
        if(unsafe!=200 || dead!=100) return 3;
        out<<n<<','<<bank/runs<<','<<detector/runs<<','<<unsafe<<','<<dead<<','
           <<runs<<','<<denied<<'\n';
    }
    return out.good()?0:1;
}
