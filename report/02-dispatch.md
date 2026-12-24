# Dispatcher
Jawad Akram  /  242686  /  module2-242686

## M1–M3   From hall call to assignment
The dispatcher creates a request allocator with fork and exec and waits for its ready reply. The ext_to_disp FIFO accepts hall calls. The parent uses unnamed pipes to pass events to the allocator and collect results. SIGALRM requests a dispatch cycle. SIGINT ends the loop and the parent reaps the child.

## M4–M5   Ordering simultaneous calls
The intake thread processes messages in order. It posts a semaphore after earlier inputs have been handled. The assignment thread uses a 1 MiB stack. A mutex protects queue and assignment state. A second semaphore counts waiting requests. A lock serializes writes so messages from the threads stay separate.

## M6–M7   Choosing a call and a car
FCFS uses arrival time and then request ID. Priority adds a waiting bonus to the initial priority. When scores tie, arrival time and ID settle the order. After selecting a call, the engine excludes unavailable, full, restricted and recalling cars. It scores the others using distance, direction, occupancy and outstanding stops. The Dispatcher tab shows the selected algorithm, queue, assignment status and waiting times.

## Recovery   A closed FIFO
A failed assignment write produces a negative reply. The queue keeps the original call ID and arrival time. An unanswered attempt becomes eligible for retry after three seconds, checked on a dispatch cycle. The reply must match the call, car and assignment timestamp. A late reply from an older attempt cannot complete a newer assignment.

## xv6   System call tracing
settrace accepts 0 or 1. The kernel uses a per-process flag to print the PID, syscall name, number and result after a traced call returns. Fork passes the flag to the child. tracetest checks independent disabling. The console verifier expects getpid records in parent, child, parent order.

## Final check
Send equal-priority UP and DOWN requests together. Confirm that the earlier ID wins and both IDs survive recall. Close and reopen the assignment FIFO and check that the original ID is delivered.
