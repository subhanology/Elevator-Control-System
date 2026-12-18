
import os
import pandas as pd
import matplotlib.pyplot as plt

csv_path = "results/ahmad_resource_results.csv"
output_dir = "results"

if not os.path.exists(csv_path):
    raise FileNotFoundError(
        "Run ahmad_resource_experiment first."
    )

os.makedirs(output_dir, exist_ok=True)
df = pd.read_csv(csv_path)

# Graph 1: Execution time comparison
plt.figure(figsize=(10, 6))

plt.plot(
    df["concurrent_tasks"],
    df["banker_batch_time_us"],
    marker="o",
    label="Banker's Algorithm - Concurrent Requests"
)

plt.plot(
    df["concurrent_tasks"],
    df["deadlock_detection_time_us"],
    marker="s",
    label="Deadlock Detection"
)

plt.xlabel("Number of Concurrent Maintenance Tasks")
plt.ylabel("Average Execution Time (microseconds)")
plt.title("Ahmad - Maintenance Resource Algorithm Performance")
plt.legend()
plt.grid(True)
plt.tight_layout()

plt.savefig(
    os.path.join(output_dir, "ahmad_algorithm_performance.png"),
    dpi=300
)
plt.close()

# Graph 2: Denied requests and detected deadlock outcomes
plt.figure(figsize=(10, 6))

plt.plot(
    df["concurrent_tasks"],
    df["banker_denied_requests"],
    marker="o",
    label="Banker Denied Requests"
)

plt.plot(
    df["concurrent_tasks"],
    df["deadlocked_tasks"],
    marker="s",
    label="Deadlocked Tasks"
)

plt.xlabel("Number of Concurrent Maintenance Tasks")
plt.ylabel("Average Number of Requests / Tasks")
plt.title("Ahmad - Resource Allocation and Deadlock Outcomes")
plt.legend()
plt.grid(True)
plt.tight_layout()

plt.savefig(
    os.path.join(output_dir, "ahmad_unsafe_deadlock_states.png"),
    dpi=300
)
plt.close()

print("Ahmad's experiment graphs generated successfully.")
print(" - results/ahmad_algorithm_performance.png")
print(" - results/ahmad_unsafe_deadlock_states.png")
