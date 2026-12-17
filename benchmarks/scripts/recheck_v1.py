"""Independent second pass on flagged rows, never pooled with the formal repetitions."""
import csv,os,json,re,statistics as st,subprocess as sp,sys
from pathlib import Path
r=Path(sys.argv[1]).resolve()
m=json.loads((r/'manifest.json').read_text())
cpu=m['cpu']
if os.geteuid()==0 or cpu not in os.sched_getaffinity(0):sys.exit('CPU not available or root')
if not (r/'processed/retest.csv').exists():sys.exit(0)
for line in (r/'environment/source.sha256').read_text().splitlines():
    import hashlib
    h,p=line.split(' ',1)
    if p.endswith(('.cpp','.hpp','CMakeLists.txt')) and hashlib.sha256(Path(p).read_bytes()).hexdigest()!=h:
        sys.exit('Source changed: '+p)
with (r/'processed/retest.csv').open() as f:todo=list(csv.DictReader(f))
rows=[]
for g,app in enumerate(['allocation_bench','unpooled_bench','growth_bench','pool_metadata_bench','chunk_policy_bench','pmr_container_bench'],1):
    block=[x for x in todo if x['group']=='B'+str(g)]
    if not block:continue
    out=r/'raw'/f'recheck_B{g}.json'
    if out.exists():raise FileExistsError(out)
    filt='^('+'|'.join(re.escape(x['benchmark_name']) for x in block)+')$'
    command=['taskset','-c',str(cpu),str(r.parent.parent/'bin'/app),'--benchmark_filter='+filt,
             '--benchmark_repetitions=5','--benchmark_min_time=0.1s','--benchmark_out_format=json','--benchmark_out='+str(out)]
    with (r/'logs'/f'recheck_B{g}.log').open('w') as log:
        print(*command,file=log,flush=True)
        sp.run(command,stdout=log,stderr=log,check=True)
    records=json.loads(out.read_text())['benchmarks']
    for x in block:
        runs=[y for y in records if y['run_type']=='iteration' and y['run_name']==x['benchmark_name']]
        assert len(runs)==5
        ns=[y.get('event_ns',y['cpu_time']*dict(ns=1,us=1000,ms=1000000,s=1e9)[y['time_unit']]/y['units']) for y in runs]
        rows.append(dict(case=x['benchmark_name'],metric=x['metric'],original_ns=x['ns_median'],original_cv=x['ns_cv'],
                         recheck_ns=st.median(ns),recheck_cv=st.stdev(ns)/st.mean(ns),relative_shift=st.median(ns)/float(x['ns_median'])-1))
with (r/'processed/recheck.csv').open('w') as f:
    w=csv.DictWriter(f,rows[0].keys());w.writeheader();w.writerows(rows)
print(len(rows),'cases rechecked')
