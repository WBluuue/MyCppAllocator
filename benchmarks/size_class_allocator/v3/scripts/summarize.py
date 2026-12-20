"""Independent process statistics, trace reconciliation and nearest-rank tails."""
from pathlib import Path
from collections import defaultdict, Counter
import array,csv,json,sys,statistics as st,gzip,math,hashlib
r=Path(sys.argv[1]).resolve()
out=r/'processed'
out.mkdir(exist_ok=True)
def jsonrows(p):
    if p.exists():
        with p.open() as f:
            for line in f:yield json.loads(line)
def save(name,rows):
    rows=list(rows)
    if not rows:return
    with (out/(name+'.csv')).open('w',newline='') as f:
        w=csv.DictWriter(f,fieldnames=list(dict.fromkeys(k for row in rows for k in row)),
                         restval='NA',lineterminator='\n')
        w.writeheader();w.writerows(rows)
def stats(v):
    mean=st.mean(v)
    sd=st.stdev(v) if len(v)>1 else None
    return dict(records=len(v),median=st.median(v),mean=mean,sd=sd if sd is not None else 'NA',
                cv_pct=100*sd/mean if mean and sd is not None else 'NA',minimum=min(v),maximum=max(v))
def med(v):return st.median(v) if v else 'NA'
def ratio(x,y):return x/y if y else 'NA'
def key(k,v,phase='formal'):
    study,mode,work,n,api,order=k.split('-')
    return dict(id=k,arm=v,phase=phase,study=study,mode=mode,work=work,n=int(n),api=api,order=order)
events='cycles instructions branches branch_misses l1_miss l3_miss walk llc_load_miss'.split()
plan=list(csv.DictReader((r/'matrix.csv').open()))
versions={x['id']:x['versions'].split() for x in plan}
status=Counter()
speed=defaultdict(list)
perfs=defaultdict(list)
processes=[]
for phase in ['formal','auto','target']:
    for x in jsonrows(r/'raw'/('speed-'+phase+'.jsonl')):
        k,v=x['id'],x['v']
        d=x['rows'][0]
        assert d['ns']>=100000000 and d['rounds']>0
        z=d['rounds']*d['per_round']
        t=d['ns']/z
        row=dict(**key(k,v,phase),rep=x['rep'],ns_per_unit=t,units_s=1e9/t,rounds=d['rounds'],
                 per_round=d['per_round'],minor_batch=d['minor']/d['rounds'],major_batch=d['major']/d['rounds'])
        if 'phase_batches' in d:
            for field in ['alloc_minor','free_minor','alloc_major','free_major']:
                row[field]=d[field]/d['phase_batches']
        for e in events:
            if e in events[4:] and row['api']!='Visit':continue
            record=dict(value='NA',running_pct='NA')
            if d.get(e,'NA')!='NA':
                frac=d[e+'_running']/d[e+'_enabled']
                if frac>0:record=dict(value=d[e]/frac/d['counted_units'],running_pct=frac*100)
            row[e]=record['value']
            perfs[k,v,phase,e].append(record)
        speed[k,v,phase].append(row)
        processes.append(row)
        status['speed',phase,k,v]+=1
save('speed_processes',processes)
speed_summary=[];comparisons=[]
for (k,v,phase),rows in sorted(speed.items()):
    rows.sort(key=lambda x:x['rep'])
    vals=[x['ns_per_unit'] for x in rows]
    extra={field:med([x[field] for x in rows if x.get(field,'NA')!='NA']) for field in
           ['units_s','minor_batch','major_batch','alloc_minor','free_minor','alloc_major','free_major',*events]}
    speed_summary.append(dict(**key(k,v,phase),unit='ns/node' if rows[0]['api']=='Visit' else 'ns/pair',**stats(vals),**extra))
    for base in versions[k][:versions[k].index(v)]:
        baseline=sorted(speed.get((k,base,phase),[]),key=lambda x:x['rep'])
        if [x['rep'] for x in baseline]!=[x['rep'] for x in rows]:continue
        ref=[x['ns_per_unit'] for x in baseline]
        ratios=[a/b for a,b in zip(ref,vals)]
        comparisons.append(dict(**key(k,v,phase),baseline=base,baseline_ns=med(ref),candidate_ns=med(vals),
                               speedup=med(ref)/med(vals),paired_ratio=med(ratios),wins=sum(x>1 for x in ratios),
                               paired_min=min(ratios),paired_max=max(ratios)))
save('speed',speed_summary);save('comparison',comparisons)
counters=[]
for (k,v,phase,e),rows in sorted(perfs.items()):
    vals=[x['value'] for x in rows if x['value']!='NA']
    counter=dict(**key(k,v,phase),event=e,valid=len(vals),attempts=len(rows),
                 min_running_pct=min([x['running_pct'] for x in rows if x['value']!='NA'],default='NA'),
                 per_1000=med(vals)*1000 if vals else 'NA')
    counters.append(counter| (stats(vals) if vals else {}))
save('pmu',counters)
mem=defaultdict(list)
local=[];shapes=[];activity=[];snapshots=[]
for x in jsonrows(r/'raw/trace-formal.jsonl'):
    k,v=x['id'],x['v']
    status['trace','formal',k,v]+=1
    info=key(k,v)
    for d in x['rows']:
        stage=d['stage']
        if stage in ['creation','visit']:
            local.append(info|d)
        if stage=='requests':
            for part in d['shapes'].strip(',').split(','):
                b,a,route,n=part.split(':')
                shapes.append(info|dict(bytes=b,alignment=a,route=route,calls=n))
        if stage=='activity':activity.append(info|d)
        if 'current' not in d:continue
        assert d['allocated_bytes']-d['freed_bytes']==d['current']
        assert d['current']==sum(d[z] for z in ['requested','rounding','idle','header','tail','bypass'])
        assert d['empty']+d['partial']+d['full']==d['units'] and d['partial']==sum(d['partial'+str(i)] for i in range(4))
        if stage=='release':assert d['current']==0 and d['calls']==d['frees']
        if stage=='drained':assert d['live']==0 and d['empty']==d['units']
        d.pop('occupancy')
        if v=='V2':d['head_changes']='NA'
        d.update(util=ratio(d['requested']+d['bypass_requested'],d['current']),
                 pooled_util=ratio(d['requested'],d['current']-d['bypass']),
                 internal=ratio(d['rounding'],d['blocks']),
                 empty_fraction=ratio(d['reclaimable'],d['current']-d['bypass']),
                 transitions_per_pair=ratio(d['opened']+d['filled'],d['pairs']) if v!='V2' else 'NA',
                 switches_per_alloc=ratio(d['switches'],d['pooled']))
        snapshots.append(dict(**info,rep=x['rep'],**d))
        mem[k,v,stage].append(d)
memory=[]
for (k,v,stage),rows in sorted(mem.items()):
    # All discrete byte accounts must be repeatable for a given logical trace.
    for d in rows[1:]:assert d==rows[0],(k,v,stage)
    memory.append(dict(**key(k,v),repetitions=len(rows),**rows[0]))
save('memory',memory);save('snapshots',snapshots)
save('locality',local);save('requests',shapes);save('activity',activity)
capacity=[]
for p in sorted((r/'logs').glob('release-*-validate.log')):
    for line in p.read_text().splitlines():
        if line.startswith('block='):
            capacity.append(dict(arm=p.name.split('-')[1],**dict(item.split('=') for item in line.split())))
save('capacity',capacity)

def quant(h):
    length=sum(h.values())
    vals=sorted(h)
    def percentile(p):
        rank=math.ceil(length*p);acc=0
        for x in vals:
            acc+=h[x]
            if acc>=rank:return x
    return dict(samples=length,mean=sum(i*h[i] for i in h)/length,p50=percentile(.5),
                p95=percentile(.95),p99=percentile(.99),p999=percentile(.999),maximum=vals[-1])
tails=defaultdict(Counter)
latprocess=[]
for phase in ['formal','target']:
    for x in jsonrows(r/'raw'/('latency-'+phase+'.jsonl')):
        k,v=x['id'],x['v']
        status['latency',phase,k,v]+=1
        d=x['rows'][0]
        with gzip.open(r/'raw'/d['file'],'rb') as f:values=array.array('Q',f.read())
        if sys.byteorder!='little':values.byteswap()
        assert len(values)==d['samples']
        types=['allocate','deallocate'] if len(values)==200000 else ['timer' if '-Timer-' in k else 'pair']
        for i,op in enumerate(types):
            h=Counter(values[i*100000:(i+1)*100000])
            tails[k,v,phase,op].update(h)
            latprocess.append(dict(**key(k,v,phase),operation=op,rep=x['rep'],**quant(h)))
latencies=[dict(**key(k,v,p),operation=op,**quant(h)) for (k,v,p,op),h in sorted(tails.items())]
save('latency',latencies);save('latency_processes',latprocess)
expected={}
selection=json.loads((r/'selection.json').read_text()) if (r/'selection.json').exists() else {}
for x in plan:
    for phase in ['formal','auto','target']:
        if phase=='formal' or (x['kind']=='speed' and x['id'] in selection.get(phase,[])) or (x['kind']=='latency' and phase=='target'):
            expected[x['kind'],phase,x['id'],x['version']]=int(x['reps'])
missing={str(k):[n,status[k]] for k,n in expected.items() if n!=status[k]}
summary=dict(cases=len(plan),cases_by_type=dict(Counter(x['kind']+'_'+x['study'] for x in plan)),
             speed_processes=dict(Counter(x['phase'] for x in processes)),
             latency_processes={p:sum(n for (kind,phase,k,v),n in status.items() if kind=='latency' and phase==p) for p in ['formal','target']},
             memory_records=sum(x['mode']=='Memory' for x in snapshots),
             trace_processes=sum(n for (t,_,_,_),n in status.items() if t=='trace'),
             memory_processes=sum(n for (t,_,k,_),n in status.items() if t=='trace' and '-Memory-' in k),
             samples={p:{t:sum(x['samples'] for x in latencies if x['phase']==p and (x['operation']=='timer')==t)
                          for t in (True,False)} for p in ['formal','target']},
             missing=missing,failures=list(jsonrows(r/'logs/failures.jsonl')))
(out/'inventory.json').write_text(json.dumps(summary,indent=2))
print(json.dumps(summary,indent=2)[:1200])
