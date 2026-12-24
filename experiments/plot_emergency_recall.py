from chart import graph, read
from statistics import mean
rows = read("emergency_recall_results")
assert len(rows)==90 and all(int(r["completed"])==1 for r in rows)
times = [[int(r["completion_time_ms"]) for r in rows if int(r["active_cars"])==n] for n in (1,2,3)]
graph("emergency_recall_graph","Time until all participating cars finish recall",[1,2,3],
      "Active cars","Simulated time (ms)",{"Mean":[mean(t) for t in times],"Slowest":[max(t) for t in times]})
