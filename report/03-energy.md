# Energy and Maintenance
Ahmad Goraya  /  242716  /  module3-242716

## M1–M3   Monitoring and alarms
The maintenance process starts an energy audit child with fork and exec before starting its threads. Two unnamed pipes carry samples and audit replies. The car_to_energy FIFO carries travel and state changes. Fault messages go to energy_to_car and energy_to_disp. SIGUSR2 requests a simulated motor fault on B. SIGINT stops sampling and the child is reaped.

## M4–M5   Sampling and repair jobs
The energy and maintenance pthreads use 1 MiB stacks. A semaphore signals a fresh sample. Mutexes protect energy totals and fault records. The monitor uses elapsed time, travelled floors and completed trips to estimate energy. These are simulated readings. A recall return adds movement without counting a passenger trip.

## M6–M7   Allocation and detection
The live pool has two technicians, two bays and two kits. Each active repair holds one of each. One car can have multiple faults but only one job in service at once. A queued job waits for a release. Finishing one fault must keep the car restricted if a second critical fault remains.

Banker’s algorithm tests a proposed allocation against maximum remaining demand. Detection checks whether current requests can finish with the available units and resources released by other jobs. The Energy and Maintenance tab shows energy by car, current jobs, resource availability and algorithm results.

## xv6   Page limits
setmemlimit sets a page cap for the calling process. The kernel checks eager allocation and lazy address-space growth. It also checks executable segments and stack space during exec. Fork inherits the cap. memtest exercises invalid limits, growth, shrinking, first touch of a lazy page and an inherited limit.

## Final check
Start three jobs together and check that only two receive full resource sets. Try to resolve a queued job, release an active one and verify the waiting job starts. Then submit two faults for one car and check restrictions after each repair.
