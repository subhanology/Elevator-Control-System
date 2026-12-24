from chart import graph, read
rows = read("fcfs_priority_results")
x = sorted({int(r["calls"]) for r in rows})
for key,suffix,title in [("mean_ms","","All calls share the same mean wait"),
                         ("urgent_mean_ms","_urgent","Priority reduces the urgent caller’s wait"),
                         ("normal_mean_ms","_normal","Normal calls wait longer under priority")]:
    values = {a:[float(r[key]) for r in rows if r["algorithm"]==a] for a in ["FCFS","Priority"]}
    if key=="mean_ms":
        assert values["FCFS"]==values["Priority"]
        values={"Both policies":values["FCFS"]}
    graph("fcfs_priority_graph"+suffix,title,x,"Simultaneous hall calls","Mean assignment wait (ms)",values)
