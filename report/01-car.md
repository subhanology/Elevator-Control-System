# Car Controller
Subhan Iqbal  /  242731  /  module1-242731

## M1–M3   Processes, IPC and signals
The controller creates three workers with fork and exec. Each owns one car and reports its PID when ready. Unnamed pipes carry commands and snapshots. The disp_to_car FIFO brings assignments. The car_to_disp FIFO returns telemetry and replies. The controller checks child exits with waitpid and marks a failed car unavailable while the other cars continue.

SIGUSR1 requests an emergency stop. SIGRTMIN requests recall for the worker group. The handlers only set flags. The worker loop changes the car state under its mutex. SIGINT and SIGTERM start shutdown.

## M4–M5   Movement and doors
Two pthreads with 1 MiB stacks share the elevator. Semaphores pass the next tick to the movement or door thread. The mutex protects stops, occupancy and snapshots. Movement takes 500 ms per floor. Each door step takes 300 ms. A car with open doors must stay on its floor.

## M6–M7   Stop selection and controls
SCAN goes to the building boundary before reversing. LOOK reverses at the last requested floor. The Car Controller tab sends the selected algorithm to the live workers and displays their reported state, pending stops, load, doors, recall status, PIDs and stack sizes.

## xv6   Weighted scheduling
setprocweight accepts values 1–100. The scheduler selects a runnable process with the smallest stride pass. A larger weight adds a smaller stride. A child inherits its parent’s settings. On one hart, weighttest compares work at weights 10 and 40 over a shared tick window. The expected direction is more work at 40. The individual and combined guest runs measured work ratios of 8.08 and 8.24 respectively. These are observed workload results, and can vary between executions.

## Final check
At Floor 5, request Floors 7 and 3 while heading up. SCAN should travel 12 floors and LOOK 6. Stop a car during recall, remove only one of two restrictions and confirm it stays still until both restrictions clear.
