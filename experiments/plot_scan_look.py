from chart import graph, read
rows = read("scan_look_results")
x = sorted({int(r["stop_count"]) for r in rows})
for key,name,label,title in [
    ("average_wait_ms","average_wait","Mean wait (ms)","Time to serve a passenger stop"),
    ("total_travel_distance","total_distance","Mean distance (floors)","Distance travelled per workload")]:
    graph("graphs/scan_look_"+name,title,x,"Passenger stops",label,
          {a:[float(r[key]) for r in rows if r["algorithm"]==a] for a in ["SCAN","LOOK"]})
