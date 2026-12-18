
import csv
import matplotlib.pyplot as plt

input_file = "results/fcfs_priority_results.csv"

results = {
    "FCFS": {"x": [], "y": []},
    "Priority": {"x": [], "y": []}
}

with open(input_file, newline="") as file:
    reader = csv.DictReader(file)

    for row in reader:
        algorithm = row["algorithm"]

        results[algorithm]["x"].append(
            int(row["simultaneous_hall_calls"])
        )

        results[algorithm]["y"].append(
            float(row["average_request_to_assignment_ms"])
        )

plt.figure(figsize=(10, 6))

for algorithm, values in results.items():
    plt.plot(
        values["x"],
        values["y"],
        marker="o",
        label=algorithm
    )

plt.xlabel("Number of Simultaneous Hall Calls")
plt.ylabel("Average Request-to-Assignment Time (ms)")
plt.title("FCFS vs Priority Scheduling Performance")
plt.legend()
plt.grid(True)
plt.tight_layout()

plt.savefig("results/fcfs_priority_graph.png", dpi=300)
plt.show()

print("Graph saved to results/fcfs_priority_graph.png")
