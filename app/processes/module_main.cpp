#include "processes/EnergyRuntime.h"
#include "processes/DispatchRuntime.h"
#include "processes/CarRuntime.h"
#include "signals/SignalHandler.h"
#include <cstdlib>
#include <iostream>

namespace {
    using elevator::signals::SignalHandler;
    using elevator::ipc::PipeChannel;

    struct WorkerArgs
    {
        std::string role;
        int pipeReadFd = -1;
        int pipeWriteFd = -1;
        std::string ipcDir;
        char elevatorId = '\0';
    };

    bool parseArgs(int argc, char *argv[], WorkerArgs &out)
    {
        for (int i = 1; i + 1 < argc; i += 2)
        {
            const std::string flag = argv[i];
            const std::string val = argv[i + 1];

            if (flag == "--module")
            {
                out.role = val;
            }
            else if (flag == "--pipe-read")
            {
                out.pipeReadFd = std::atoi(val.c_str());
            }
            else if (flag == "--pipe-write")
            {
                out.pipeWriteFd = std::atoi(val.c_str());
            }
            else if (flag == "--ipc-dir")
            {
                out.ipcDir = val;
            }
            else if (flag == "--elevator-id" && !val.empty())
            {
                out.elevatorId = val[0];
            }
        }

        const bool commonArgsValid =
            !out.role.empty() &&
            out.pipeReadFd >= 0 &&
            out.pipeWriteFd >= 0;

        if (out.role == "car_worker")
        {
            return commonArgsValid &&
                   !out.ipcDir.empty() &&
                   (out.elevatorId == 'A' ||
                    out.elevatorId == 'B' ||
                    out.elevatorId == 'C');
        }

        return commonArgsValid && !out.ipcDir.empty();
    }

} // namespace

int main(int argc, char *argv[])
{
    if (!SignalHandler::installHandlers())
    {
        return 1;
    }

    WorkerArgs args{};
    if (!parseArgs(argc, argv, args))
    {
        std::cerr << "Invalid arguments to elevator_module_proc\n";
        return 1;
    }

    PipeChannel supervisorPipe = PipeChannel::adoptEnds(args.pipeReadFd, args.pipeWriteFd);

    if (args.role == "car_worker")
    {
        return elevator::car_controller::runCarWorkerProcess(supervisorPipe, args.elevatorId);
    }
    if (args.role == "car_controller")
    {
        return elevator::car_controller::runCarControllerProcess(supervisorPipe, args.ipcDir);
    }
    if (args.role == "dispatcher")
    {
        return elevator::dispatcher::runDispatcherProcess(supervisorPipe, args.ipcDir);
    }
    if (args.role == "request_allocator_worker")
    {
        return elevator::dispatcher::runRequestAllocationWorker(supervisorPipe);
    }
    if (args.role == "energy_audit")
        return elevator::energy_maintenance::runEnergyAudit(supervisorPipe);
    if (args.role == "energy_maintenance")
    {
        return elevator::energy_maintenance::runEnergyMaintenanceProcess(supervisorPipe, args.ipcDir);
    }
    return 1;
}
