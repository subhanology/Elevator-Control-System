from chart import graph, read
rows = read("ahmad_resource_results")
x = [int(r["jobs"]) for r in rows]
def col(key):
    return [float(r[key]) for r in rows]
graph("ahmad_algorithm_performance","Time to analyse one resource snapshot", x,
      "Concurrent maintenance jobs","Mean time (µs)",
      {"Banker safety":col("banker_us"), "Deadlock detection":col("detector_us")})
graph("ahmad_unsafe_deadlock_states","Unsafe and deadlocked resource states", x,
      "Concurrent maintenance jobs","States per 300 scenarios",
      {"Unsafe":col("unsafe_states"),"Deadlocked":col("deadlocked_states")})
