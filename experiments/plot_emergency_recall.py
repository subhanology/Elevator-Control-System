import csv
import statistics
import sys
from collections import defaultdict
import matplotlib.pyplot as plt

path = sys.argv[1] if len(sys.argv) > 1 else "results/emergency_recall_results.csv"
values = defaultdict(list)
with open(path, newline="", encoding="utf-8") as handle:
    for row in csv.DictReader(handle):
        if row["completed"] == "1":
            values[int(row["active_cars"])].append(float(row["completion_time_ms"]))

if not values:
    raise SystemExit("No completed recall runs found in " + path)
xs = sorted(values)
means = [statistics.mean(values[x]) for x in xs]
plt.figure(figsize=(8, 5))
plt.plot(xs, means, marker="o")
plt.xticks(xs)
plt.xlabel("Number of active elevator cars")
plt.ylabel("Time until all active cars complete recall (ms)")
plt.title("Emergency Recall Completion Time")
plt.grid(True, alpha=0.3)
plt.tight_layout()
output = path.rsplit(".", 1)[0] + ".png"
plt.savefig(output, dpi=160)
print("Graph saved:", output)
