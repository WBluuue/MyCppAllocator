"""Recompute statistics and byte conservation directly from the archived records."""
from pathlib import Path
import array, collections, csv, gzip, json, math, statistics as st, sys

r=Path(sys.argv[1]).resolve()
out=r/'processed'
out.mkdir(exist_ok=True)
plan=list(csv.DictReader((r/'matrix.csv').open()))
meta={x['id']:x for x in plan}
planned={(x['kind'],x['id'],x['arm']):int(x['reps']) for x in plan}
coverage=collections.Counter()

def read(path):
    if path.exists():
        with path.open() as f:
            yield from (json.loads(row) for row in f)

def save(name,rows):
    rows=list(rows)
    if not rows:return
    with (out/(name+'.csv')).open('w',newline='') as f:
        w=csv.DictWriter(f,fieldnames=list(dict.fromkeys(k for row in rows for k in row)),restval='NA',lineterminator='\n')
        w.writeheader();w.writerows(rows)

def key(x,phase):
    return dict(id=x['id'],arm=x['arm'],phase=phase,**{k:meta[x['id']][k] for k in ('group','mode','work','n','api','order')})

def stats(xs):
    mean=st.mean(xs)
    sd=st.stdev(xs) if len(xs)>1 else 0
    return dict(count=len(xs),median=st.median(xs),mean=mean,sd=sd,cv_pct=100*sd/mean if mean else 'NA',minimum=min(xs),maximum=max(xs))

def ratio(a,b):return a/b if b else 'NA'

def records(kind,phase):
    seen=set()
    for x in read(r/'raw'/f'{kind}-{phase}.jsonl'):
        k=(kind,x['id'],x['arm'])
        assert (k,x['rep']) not in seen
        seen.add((k,x['rep']))
        if phase=='formal':coverage[k]+=1
        yield x

speed=[]
sby=collections.defaultdict(list)
for phase in ('formal','retest'):
    for x in records('speed',phase):
        d=x['rows'][0]
        n=d['rounds']*d['per_round']
        assert n>0 and d['ns']>0
        row=dict(**key(x,phase),rep=x['rep'],clock=meta[x['id']]['clock'],unit=meta[x['id']]['unit'],
                 ns_unit=d['ns']/n,units_s=1e9*n/d['ns'],rounds=d['rounds'],per_round=d['per_round'],
                 minor_round=d['minor']/d['rounds'],major_round=d['major']/d['rounds'],elapsed_ns=d['ns'])
        speed.append(row);sby[x['id'],x['arm'],phase].append(row)
save('speed_processes',speed)
base=['id','arm','phase','group','mode','work','n','api','order','clock','unit']
speed_summary=[]
comparisons=[]
for (k,v,phase),rows in sorted(sby.items()):
    rows.sort(key=lambda x:x['rep'])
    med=stats([x['ns_unit'] for x in rows])
    speed_summary.append(dict(**{field:rows[0][field] for field in base},**med,
         units_s=st.median(x['units_s'] for x in rows),minor_round=st.median(x['minor_round'] for x in rows),
         major_round=st.median(x['major_round'] for x in rows)))
    for ref in meta[k]['arms'].split():
        if ref==v:break
        other=sorted(sby.get((k,ref,phase),[]),key=lambda x:x['rep'])
        if len(other)!=len(rows):continue
        assert [x['rep'] for x in rows]==[x['rep'] for x in other]
        ratios=[a['ns_unit']/b['ns_unit'] for a,b in zip(other,rows)]
        comparisons.append(dict(**key(dict(id=k,arm=v),phase),baseline=ref,baseline_ns=st.median(x['ns_unit'] for x in other),
            candidate_ns=med['median'],speedup=st.median(x['ns_unit'] for x in other)/med['median'],paired_median=st.median(ratios),
            faster=sum(q>1 for q in ratios),paired_min=min(ratios),paired_max=max(ratios)))
save('speed',speed_summary);save('comparison',comparisons)

events=['cycles','instructions','branches','branch_misses','l1_miss','l3_miss','walk','llc_load_miss']
pby=collections.defaultdict(list)
pmu=[]
for x in records('pmu','formal'):
    d=x['rows'][0]
    for event in events:
        value='NA';running='NA'
        if isinstance(d.get(event),int) and d[event+'_running']>0:
            running=d[event+'_running']/d[event+'_enabled']
            value=d[event]/running/d['counted_units']
        row=dict(**key(x,'formal'),rep=x['rep'],event=event,unit=meta[x['id']]['unit'],
                  value=value,running_fraction=running,raw=d.get(event,'NA'),counted_units=d['counted_units'])
        pmu.append(row);pby[x['id'],x['arm'],event].append(row)
save('pmu_processes',pmu)
ps=[]
for (k,v,e),rows in sorted(pby.items()):
    valid=[x['value'] for x in rows if x['value']!='NA']
    ps.append(dict(**key(dict(id=k,arm=v),'formal'),event=e,unit=rows[0]['unit'],
                   valid=len(valid),attempts=len(rows),min_running_fraction=min((x['running_fraction'] for x in rows if x['value']!='NA'),default='NA'),
                   **(stats(valid) if valid else dict(median='NA'))))
save('pmu',ps)

memory=[]
mby=collections.defaultdict(list)
activities=[]
for x in records('trace','formal'):
    snapshots=[d.copy() for d in x['rows'] if 'current' in d]
    for i,d in enumerate(snapshots):
        assert d['current']==d['requested']+d['rounding']+d['idle']+d['header']+d['tail']+d['bypass']
        assert d['allocated_bytes']-d['freed_bytes']==d['current']
        assert d['empty']+d['partial']+d['full']==d['pages']
        entries=[part.split(':') for part in d.pop('occupancy').strip(',').split(',') if part]
        assert len(entries)==d['pages']
        assert sum(int(b)*int(u) for _,_,b,u in entries)==d['blocks']
        if d['stage']=='release':assert d['current']==0 and d['calls']==d['frees']
        if d['stage']=='drain':
            assert d['live']==0 and d['empty']==d['pages']
            arm=x['arm']
            limit=math.inf if arm=='V3' else int(arm[-1]) if arm.startswith('L') or arm=='E0' else 1
            assert d['current']<=limit*98304
        d.update(util=ratio(d['requested']+d['bypass_requested'],d['current']),fragment=ratio(d['rounding'],d['blocks']),
                 empty_fraction=ratio(d['empty_bytes'],d['current']-d['bypass']))
        row=dict(**key(x,'formal'),rep=x['rep'],**d)
        memory.append(row);mby[x['id'],x['arm'],d['stage']].append(row)
    by={d['stage']:d for d in snapshots}
    if 'warm' in by and 'steady' in by:
        before,after=by['warm'],by['steady']
        mode=meta[x['id']]['mode']
        rounds=4 if mode in ('Repeated','Cycle') else 8 if mode=='Churn' else 1
        scope='after_warm'
    elif 'idle' in by and 'regrowth' in by:
        before,after=by['idle'],by['regrowth'];rounds=1;scope='regrowth'
    elif 'before' in by and 'after' in by:
        before,after=by['before'],by['after'];rounds=1;scope='event'
    elif 'before_replacement' in by and 'after' in by:
        before,after=by['before_replacement'],by['after'];rounds=1;scope='replacement'
    else:continue
    fields=['calls','frees','page_allocs','reclaimed','reclaimed_bytes','empty_reused','partial_to_empty','partial_to_full','full_to_partial','allocs','returns']
    activities.append(dict(**key(x,'formal'),rep=x['rep'],scope=scope,rounds=rounds,**{k:(after[k]-before[k])/rounds for k in fields}))
save('memory_processes',memory)
summary=[]
for (k,v,stage),rows in sorted(mby.items()):
    reference={a:b for a,b in rows[0].items() if a!='rep'}
    # Exact traces have identical logical and byte counts regardless of absolute address.
    assert all({a:b for a,b in row.items() if a!='rep'}==reference for row in rows),(k,v,stage)
    summary.append(dict(**reference,repetitions=len(rows)))
save('memory',summary);save('activity',activities)

def quant(counts):
    n=sum(counts.values())
    def percentile(q):
        rank=math.ceil(q*n);acc=0
        for val,count in sorted(counts.items()):
            acc+=count
            if acc>=rank:return val
    return dict(samples=n,mean=sum(v*c for v,c in counts.items())/n,p50=percentile(.5),p95=percentile(.95),p99=percentile(.99),p999=percentile(.999),maximum=max(counts))
tails=collections.defaultdict(collections.Counter);latproc=[]
for phase in ('formal','retest'):
    for x in records('latency',phase):
        d=x['rows'][0]
        with gzip.open(r/'raw'/d['file'],'rb') as f:values=array.array('Q',f.read())
        if sys.byteorder!='little':values.byteswap()
        assert len(values)==d['samples']
        if d['split']:
            n=len(values)//2
            scopes={'allocate':values[:n],'deallocate':values[n:]}
        else:scopes={'timer' if 'Timer' in x['id'] else 'event':values}
        for op,data in scopes.items():
            histogram=collections.Counter(data)
            tails[x['id'],x['arm'],phase,op].update(histogram)
            latproc.append(dict(**key(x,phase),rep=x['rep'],operation=op,**quant(histogram)))
latencies=[dict(**key(dict(id=k,arm=v),phase),operation=op,**quant(h)) for (k,v,phase,op),h in sorted(tails.items())]
save('latency',latencies);save('latency_processes',latproc)
missing={str(k):[expected,coverage[k]] for k,expected in planned.items() if coverage[k]!=expected}
extra={str(k):v for k,v in coverage.items() if k not in planned}
assert not missing and not extra,(missing,extra)
selection=json.loads((r/'selection.json').read_text())
expected_retests=sum(5*len(meta[k]['arms'].split()) for k in selection)
assert sum(x['phase']=='retest' for x in speed)==expected_retests
lat_retest={x['id'] for x in plan if x['kind']=='latency' and (x['id'] in selection or x['group'] in ('B4','Control'))}
assert len([x for x in read(r/'raw/latency-retest.jsonl')])==sum(5*len(meta[k]['arms'].split()) for k in lat_retest)
inventory=dict(matrix_entries=len(plan),cases={kind:dict(collections.Counter(x['group'] for x in plan if x['kind']==kind)) for kind in ('speed','pmu','trace','latency')},
    speed_processes=dict(collections.Counter(x['phase'] for x in speed)),
    pmu_processes=sum(n for k,n in coverage.items() if k[0]=='pmu'),
    trace_processes=sum(n for k,n in coverage.items() if k[0]=='trace'),
    snapshots=len(memory),
    latency_processes={phase:len(list(read(r/'raw'/f'latency-{phase}.jsonl'))) for phase in ('formal','retest')},
    latency_samples={phase:{op:sum(x['samples'] for x in latencies if x['phase']==phase and (x['operation']=='timer')==op) for op in (True,False)} for phase in ('formal','retest')},
    speed_retest_sets=len(selection),latency_retest_sets=len(lat_retest),missing=missing,failures=list(read(r/'logs/failures.jsonl')))
(out/'inventory.json').write_text(json.dumps(inventory,indent=2)+'\n')
print(json.dumps(inventory,indent=2))
