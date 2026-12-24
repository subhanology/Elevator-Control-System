#!/usr/bin/env bash
# Run from a full clone. The lab mode also builds and boots the four xv6 variants.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
root=$PWD
mode=${1:---source}
case "$mode" in --source|--lab) ;; *) echo "Use --source or --lab"; exit 2;; esac
python3 - <<'PY'
from pathlib import Path
import csv,re,statistics
def check(ok,detail):
    if not ok: raise SystemExit("FAIL "+detail)
cm=Path('CMakeLists.txt').read_text().split('add_library(elevator_core STATIC')[1].split(')')[0]
files=set(re.findall(r'^    ([^ ]+\.cpp)$',cm,re.M))
qt=set(re.findall(r'SOURCES \+= \$\$PWD/(.*\.cpp)',Path('elevator.pri').read_text()))
check(files==qt and len(files)>20 and all(Path(f).is_file() for f in files),'build source lists')
for name in ['ElevatorControlSystem.pro','dashboard.pro','worker.pro','main.cpp','app/processes/module_main.cpp']:
    check(Path(name).is_file(),name)
for name,count in [('scan_look',8),('fcfs_priority',16),('ahmad_resource',8),('emergency_recall',90)]:
    with open('results/'+name+'_results.csv') as f: rows=list(csv.DictReader(f))
    check(len(rows)==count,name)
    if name=='scan_look':check(all(r['completed_stops']==r['stop_count'] for r in rows),name)
    if name=='fcfs_priority':check(all(int(r['completed'])==40*int(r['calls']) for r in rows),name)
    if name=='ahmad_resource':check(all(0<=int(r['deadlocked_states'])<=int(r['unsafe_states'])<=int(r['runs']) for r in rows),name)
    if name=='emergency_recall':
        check(all(r['completed']=='1' for r in rows),name)
        for n in '123':
            sample=[int(r['completion_time_ms']) for r in rows if r['active_cars']==n]
            check(len(sample)==30 and min(sample)>0,name)
            print(n,'cars, mean simulated ms',statistics.mean(sample))
graphs=list(Path('results').rglob('*.png'))
check(len(graphs)>=8 and all(g.read_bytes().startswith(b'\x89PNG') for g in graphs),'graphs')
print('PASS: shared build sources, four datasets and graph files')
PY
bash tools/check-runtime.sh
bash tools/verify-xv6.sh
if [[ $mode == --source ]]; then
    echo "Source checks passed. Qt, CTest and QEMU require --lab."
    exit 0
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export QT_QPA_PLATFORM=offscreen
cmake -S . -B "$tmp/build" -DCMAKE_BUILD_TYPE=Debug
cmake --build "$tmp/build" --parallel 2
(cd "$tmp/build" && ctest --output-on-failure --timeout 120)
mkdir "$tmp/qt"
(cd "$tmp/qt" && qmake6 "$root/ElevatorControlSystem.pro" && make -j2 && timeout 30 ./bin/elevator_sim --headless-check)
bash tools/verify-xv6.sh --boot
echo "PASS: CMake, CTest, qmake smoke test and xv6 boot checks"
