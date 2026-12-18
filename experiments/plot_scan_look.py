
import csv
import os
import sys
import matplotlib.pyplot as plt

CSV_FILE = (
    sys.argv[1]
    if len(sys.argv) > 1
    else "results/scan_look_results.csv"
)

OUTPUT_DIR = "results/graphs"
os.makedirs(OUTPUT_DIR, exist_ok=True)

data = {
    "SCAN": {
        "stops": [],
        "wait": [],
        "distance": []
    },
    "LOOK": {
        "stops": [],
        "wait": [],
        "distance": []
    }
}

with open(CSV_FILE, newline="", encoding="utf-8") as file:
    reader = csv.DictReader(file)

    for row in reader:
        algorithm = row["algorithm"]

        data[algorithm]["stops"].append(
            int(row["stop_count"])
        )

        data[algorithm]["wait"].append(
            float(row["average_wait_ms"])
        )

        data[algorithm]["distance"].append(
            float(row["total_travel_distance"])
        )

for algorithm in ("SCAN", "LOOK"):
    if len(data[algorithm]["stops"]) != 4:
        raise ValueError(
            f"Expected four workload results for {algorithm}"
        )

# Graph 1: Number of stops vs average stop waiting time.
plt.figure(figsize=(9, 6))

for algorithm in ("SCAN", "LOOK"):
    plt.plot(
        data[algorithm]["stops"],
        data[algorithm]["wait"],
        marker="o",
        linewidth=2,
        label=algorithm
    )

plt.title("SCAN vs LOOK - Average Stop Waiting Time")
plt.xlabel("Number of Passenger Stops")
plt.ylabel("Average Stop Waiting Time (ms)")
plt.xticks([2, 4, 6, 8])
plt.grid(True)
plt.legend()
plt.tight_layout()

wait_path = os.path.join(
    OUTPUT_DIR,
    "scan_look_average_wait.png"
)

plt.savefig(wait_path, dpi=300)
plt.close()

# Graph 2: Number of stops vs total car travel distance.
plt.figure(figsize=(9, 6))

for algorithm in ("SCAN", "LOOK"):
    plt.plot(
        data[algorithm]["stops"],
        data[algorithm]["distance"],
        marker="o",
        linewidth=2,
        label=algorithm
    )

plt.title("SCAN vs LOOK - Total Car Travel Distance")
plt.xlabel("Number of Passenger Stops")
plt.ylabel("Total Travel Distance (Floors)")
plt.xticks([2, 4, 6, 8])
plt.grid(True)
plt.legend()
plt.tight_layout()

distance_path = os.path.join(
    OUTPUT_DIR,
    "scan_look_total_distance.png"
)

plt.savefig(distance_path, dpi=300)
plt.close()

print("Both experiment graphs generated successfully:")
print(wait_path)
print(distance_path)
