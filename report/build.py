"""Rebuild with python3 report/build.py from the repository root."""
from pathlib import Path
import csv, statistics
from reportlab.pdfgen.canvas import Canvas
from reportlab.lib.colors import HexColor
from reportlab.lib.utils import simpleSplit
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.lib.pagesizes import A4

root=Path(__file__).resolve().parent
results=root.parent/'results'
for face,filename in [('R','DejaVuSans'),('B','DejaVuSans-Bold')]:
    pdfmetrics.registerFont(TTFont(face,'/usr/share/fonts/truetype/dejavu/'+filename+'.ttf'))
w,h=A4
c=Canvas(str(root/'Elevator-Control-System.pdf'),pagesize=A4,invariant=1)
c.setTitle('Elevator Control System | OS Lab B2')
c.setAuthor('Subhan Iqbal, Jawad Akram and Ahmad Goraya')
navy='#142F47'; teal='#05675E'; slate='#496173'; mist='#EAF4F2'
def box(x,y,width,height,color):
    c.setFillColor(HexColor(color)); c.rect(x,h-y-height,width,height,fill=1,stroke=0)
def label(x,y,s,size=10,face='R',color=navy):
    c.setFont(face,size); c.setFillColor(HexColor(color))
    assert x+pdfmetrics.stringWidth(s,face,size)<w-20, s
    c.drawString(x,h-y,s)
def para(y,s,width=495,x=50,size=10.4,gap=15):
    for line in simpleSplit(s,'R',size,width):
        label(x,y,line,size)
        y+=gap
    return y
def page(num,section,title):
    box(0,0,w,7,teal)
    label(50,43,'AIR UNIVERSITY ISLAMABAD     /     CS-325L',9,'B',teal)
    label(444,43,'B2    /    V-B',9,'B',slate)
    label(50,83,section.upper(),10,'B',teal)
    label(50,119,title,24,'B')
    box(50,789,495,1,'#C9D8DA')
    label(50,810,'OPERATING SYSTEMS LAB     /     ELEVATOR CONTROL SYSTEM',8,'B',slate)
    label(505,810,f'{num:02} / 09',8,'B',teal)
def section(y,title,body):
    label(50,y,title,12,'B',teal)
    return para(y+21,body)+18
def note(y,s):
    box(50,y,495,71,mist); box(50,y,3,71,teal)
    assert para(y+20,s,462,65,10,14)<=y+79
def graph(name,y,wide=350):
    height=wide*4.6/8
    c.drawImage(str(results/(name+'.png')),(w-wide)/2,h-y-height,width=wide,height=height,preserveAspectRatio=True,mask='auto')
def rows(key):
    with (results/(key+'_results.csv')).open() as src: return list(csv.DictReader(src))
def table(y,headers,items,columns):
    for i,row in enumerate([headers]+items):
        box(50,y,495,29,navy if i==0 else ('#F1F5F7' if i%2 else '#E7EFF2'))
        for x,value in zip(columns,row):
            label(x,y+19,value,9,'B' if i==0 else 'R','#ffffff' if i==0 else navy)
        y+=29

page(1,'Semester project   /   System design','Elevator Control System')
label(50,149,'Instructor   Mr. Qaisar Manzoor      •      Section   BSCSev-V-B',10,'B',slate)
para(186,'Three simulated elevators serve ten floors. Passengers select a direction in the hall and a destination inside a car. The dispatcher chooses a car. A separate monitoring service updates energy estimates, tracks repairs and restricts faulty cars.')
table(253,['Module','Responsible member','Registration'],[
    ['Car Controller','Subhan Iqbal','242731'],['Dispatcher','Jawad Akram','242686'],['Energy and Maintenance','Ahmad Goraya','242716']],[62,274,450])
y=section(405,'How a hall call travels','A passenger on Floor 4 requests UP. The Qt window submits the call to the dispatcher. It first chooses a waiting request and then scores eligible cars. The chosen worker receives the pickup, updates its stop list and returns an acknowledgement. The dispatcher uses door and floor telemetry to recognize service.')
y=section(y,'Process boundaries','The supervisor launches three module processes and waits for readiness. Their children are three car workers, one request allocator and one energy audit process. The same worker executable runs different roles. Unnamed pipes link parents and children. Named FIFOs carry messages between modules.')
y=section(y,'User interface and storage','The shared Qt window polls IPC with a timer and updates the shaft view and module tabs. SQLite stores requests, telemetry, maintenance history and system events. The simulation uses an eight-passenger default capacity. Physical safety control is outside its scope.')
assert y<726
note(706,'Reading guide   Pages 2–7 pair each module with its experiment. Page 8 explains Emergency Recall. Page 9 records integration tests, contribution scope and the completed lab verification.')
c.showPage()
for i,slug in enumerate(['01-car','02-dispatch','03-energy']):
    lines=(root/(slug+'.md')).read_text().splitlines()
    page(2+i*2,f'Chapter 0{i+1}   /   Module design',lines[0][2:])
    label(50,147,lines[1],10,'B',slate)
    y=187
    for j,line in enumerate(lines):
        if line.startswith('## '):
            y=section(y,line[3:],lines[j+1])
    assert y<805,(slug,y)
    c.showPage()
    a=rows(['scan_look','fcfs_priority','ahmad_resource'][i])
    if i==0:
        page(3,'Chapter 01   /   Experiment','SCAN and LOOK')
        para(151,'Each workload size uses 40 paired trials with seed 242731. Both algorithms receive the same unique stops, initial floor and direction. The simulated wait runs from submission to the end of door opening. Distance counts floors travelled.')
        graph('graphs/scan_look_average_wait',209,373)
        graph('graphs/scan_look_total_distance',445,373)
        def at(alg,n):return next(r for r in a if r['algorithm']==alg and int(r['stop_count'])==n)
        s,l=at('SCAN',2),at('LOOK',2)
        note(698,f"At two stops SCAN averaged {s['average_wait_ms']} ms and LOOK {l['average_wait_ms']} ms. LOOK saved {float(s['total_travel_distance'])-float(l['total_travel_distance']):.2f} floors per run. With eight stops the routes were similar because requests covered more of the building.")
    if i==1:
        page(5,'Chapter 02   /   Experiment','Who waits for a car?')
        para(152,'Each of 40 paired batches per size has one urgent call. Assignments start immediately and use one slot every 250 simulated ms. FCFS serves arrival order. Priority can move the urgent call ahead of normal calls.')
        graph('fcfs_priority_graph_urgent',207,372)
        graph('fcfs_priority_graph_normal',440,372)
        f,p=[r for r in a if int(r['calls'])==20]
        note(697,f"With 20 calls the overall mean was {f['mean_ms']} ms under both policies. Urgent wait fell from {f['urgent_mean_ms']} ms to {p['urgent_mean_ms']} ms. Normal wait rose from {f['normal_mean_ms']} ms to {p['normal_mean_ms']} ms. Reordering changes who gets each slot.")
    if i==2:
        page(7,'Chapter 03   /   Experiment','Safety and deadlock')
        para(152,'For each job count, 300 matched snapshots cover three cases equally. One has spare capacity, one lets a job finish without reaching its maximum demand, and one contains a circular wait. Timing covers each whole check and excludes thread creation.')
        graph('ahmad_algorithm_performance',210,372)
        graph('ahmad_unsafe_deadlock_states',444,372)
        note(697,f"The constructed cases produced {a[0]['unsafe_states']} unsafe states and {a[0]['deadlocked_states']} deadlocks per 300. These counts reflect the inputs. At 24 jobs the mean checks took {float(a[-1]['banker_us']):.3f} µs for safety and {float(a[-1]['detector_us']):.3f} µs for detection on the measurement machine.")
    c.showPage()
page(8,'Team feature   /   Integration','Emergency Recall')
y=section(158,'One command for the car group','The dispatcher stops accepting new passenger calls, preserves existing call IDs and pauses allocation. The car controller sends SIGRTMIN through killpg to the worker process group. Each worker handles the request in its normal loop, clears regular stops and returns to Floor 1 if movement is safe.')
y=section(y,'When one car cannot return','A car with a critical fault stays restricted. The monitor checks progress and reports a stalled return. In the live test, B stopped above Floor 1 while A and C returned. After repair B completed recall. Clearing recall restores service and requeues outstanding work.')
graph('emergency_recall_graph',y,365)
a=rows('emergency_recall')
means=[statistics.mean(int(r['completion_time_ms']) for r in a if r['active_cars']==n)/1000 for n in '123']
table(y+223,['Participating cars','1 car','2 cars','3 cars'],[['Mean simulated completion']+[f'{v:.2f} s' for v in means]],[63,283,375,466])
para(y+311,'Each group size has 30 runs rotating through starting floors 10, 7 and 4. The slowest participating car sets the group time. A floor takes 500 ms and a door step takes 300 ms. Completion requires closed doors at Floor 1 in recall state. These are repeated model scenarios. The live IPC test separately checks real process behavior.')
assert y+390<789
c.showPage()
page(9,'Verification   /   Contributions','What the checks establish')
para(156,'The WSL lab log records 14 Linux test executables, a successful CMake build and 17 of 17 CTest passes (28.66 s). The qmake smoke test exited cleanly. All four xv6 variants applied, built and booted.')
table(219,['Check','Evidence','Status'],[
 ['Linux runtime','Core, module, IPC and stress tests','Passed'],
 ['Recall recovery','Stall, repair and clean shutdown','Passed'],
 ['Experiments','Four CSV files and eight graphs','Checked'],
 ['xv6 source','Three X7 diffs and X8 combined','Matched'],
 ['Qt and SQLite','17/17 CTest; qmake exit 0','Passed'],
 ['xv6 execution','3 individual + 1 combined boot','Passed'],
 ['Manual GUI','11 scenarios reported by team','Reported pass']],[62,205,431])
y=section(473,'Kernel and live system','weighttest reported high/low work ratios of 8.08 and 8.24 in separate and combined runs. memtest passed cap and inheritance checks. tracetest confirmed parent and child tracing. The live FIFO retry delivered the original call ID. SIGINT tests passed child reaping. The team reported recall, faults and recovery working in the GUI.')
y=section(y,'Contribution record','Subhan’s module covers car motion, stops, worker signals and weighted scheduling. Jawad’s covers intake, allocation, retries and tracing. Ahmad’s covers energy, fault recovery, resource safety and page limits. All three modules participate in recall. These are design responsibilities. The recall-monitor and SCAN/LOOK changes shared commit da25a60 under Subhan’s account.')
y=section(y,'Reproducing the results','See report/verification.md for console excerpts, manual observations and limitations. Run tools/final-check.sh --lab to reproduce the checks. Run tools/reproduce-experiments.sh in a separate worktree. The instructor’s unseen tests and per-member lab demonstrations remain for the assessment.')
assert y<799,y
c.showPage()
c.save()
