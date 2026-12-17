"""Statistics from raw run records only. No third-party Python dependency."""
import csv, gzip, json, math, statistics as st, sys
from collections import defaultdict,Counter
from pathlib import Path
r=Path(sys.argv[1]).resolve()
raw=r/'raw'
dst=r/'processed'
dst.mkdir(exist_ok=True)
manifest=json.loads((r/'manifest.json').read_text())
def read(path):
    with path.open() as f:return list(csv.DictReader(f))
def save(name,rows):
    if not rows:return
    keys=list(dict.fromkeys(k for x in rows for k in x))
    with (dst/(name+'.csv')).open('w') as f:
        w=csv.DictWriter(f,keys,restval='N/A');w.writeheader();w.writerows(rows)
def stats(xs,prefix):
    m=st.mean(xs)
    sd=st.stdev(xs) if len(xs)>1 else 0
    return {prefix+k:v for k,v in zip(['mean','median','sd','cv'],[m,st.median(xs),sd,sd/m if m else 'N/A'])}
matrix=read(r/'experiment_matrix.csv')
cases={x['benchmark_name']:x for x in matrix}
complete={k for k,v in manifest['groups'].items() if v=='complete'}
by=defaultdict(list)
repetitions=[]
for g in sorted(complete-{'B7','B8'}):
    data=json.loads((raw/(g+'.json')).read_text())
    for x in data['benchmarks']:
        if x['run_type']!='iteration':continue
        k=x['run_name']
        z=cases[k]
        mult={'ns':1,'us':1000,'ms':1000000,'s':1e9}[x['time_unit']]
        cpu=x['cpu_time']*mult/x['units']
        real=x['real_time']*mult/x['units']
        assert cpu>0 and real>0 and x['units']>0
        d=dict(**z,repetition=x['repetition_index'],iterations=x['iterations'],units=x['units'],
               harness_cpu_ns=cpu,harness_real_ns=real,ns=x.get('event_ns',cpu),
               metric='event_wall_ns' if 'event_ns' in x else 'cpu_ns')
        if 'event_ns' not in x:
            d['operations_s']=1e9/cpu
            if z['unit']=='pair':d['pairs_s']=1e9/cpu
        for key in ['probes','alloc_calls','buckets','load_factor','rehash']:
            if key in x:d[key]=x[key]
        repetitions.append(d);by[k].append(d)
save('repetitions',repetitions)
summary=[]
for k,records in by.items():
    assert len(records)==manifest['settings']['repetitions']
    x=records[0]
    d=dict(**cases[k],metric=x['metric'],repetitions=len(records),units=x['units'])
    for field,prefix in [('ns','ns_'),('harness_cpu_ns','cpu_'),('harness_real_ns','real_'),('operations_s','ops_s_'),('pairs_s','pairs_s_')]:
        if field in x:d.update(stats([v[field] for v in records],prefix))
    if 'probes' in x:
        d['mean_probes']=st.mean(v['probes'] for v in records)
        d['mean_position_zero_based']=d['mean_probes']-1
    for key in ['alloc_calls','buckets','load_factor','rehash']:
        if key in x:d[key]=x[key]
    summary.append(d)
save('benchmark_summary',summary)
save('retest',sorted([x for x in summary if x['ns_cv']>.05],key=lambda x:-x['ns_cv']))
comparisons=[]
index={x['benchmark_name']:x for x in summary}
for d in summary:
    base={'B1':'Direct','B2':'Direct','B3':'Direct','B4':'Array','B5':'Hybrid','B6':'PMR'}[d['group']]
    if base==d['allocator']:continue
    key=d['benchmark_name'].replace('/'+d['allocator']+'/', '/'+base+'/',1)
    if key in index:
        b=index[key]
        assert b['metric']==d['metric'] and b['unit']==d['unit']
        comparisons.append(dict(benchmark=d['benchmark_name'],baseline=key,metric=d['metric'],
          speedup_baseline_ns_over_candidate_ns=b['ns_median']/d['ns_median'],candidate_cv=d['ns_cv'],baseline_cv=b['ns_cv']))
save('comparison_summary',comparisons)
requests=read(raw/'requests.csv')
counts=Counter((x['workload'],x['bytes'],x['alignment']) for x in requests)
save('request_counts',[dict(workload=w,bytes=b,alignment=a,count=c,fraction=c/4096) for (w,b,a),c in counts.items()])
for file in ['workload_histograms','metadata']:save(file,read(raw/(file+'.csv')))
memory=[]
if 'B7' in complete:
    traces=defaultdict(list)
    for x in read(raw/'memory.csv'):traces[x['allocator'],x['mode'],x['workload'],x['n']].append(x)
    assert len(traces)==193
    for (a,m,w,n),rows in traces.items():
        states={x['phase']:x for x in rows}
        final=states['released']
        assert final['outstanding']=='0' and final['calls']==final['frees']
        x=states.get('churn',states['full'])
        memory.append(dict(**x,peak_total=final['peak'],retained=states['retained']['outstanding'],after_release=final['outstanding'],
                          frees_after_release=final['frees'],half_live=states['half']['requested'],half_outstanding=states['half']['outstanding']))
    save('memory_summary',memory)
    trade=[]
    for d in memory:
        k='B5/{allocator}/{mode}/{workload}/{n}'.format(**d)
        if k in index:trade.append(dict(**d,cpu_ns_pair=index[k]['ns_median'],pairs_s=index[k]['pairs_s_median']))
    save('time_space',trade)
lat=[]
if 'B8' in complete:
    samples=defaultdict(list)
    with gzip.open(raw/'latency.csv.gz','rt') as f:
        next(f)
        for line in f:
            a,path,op,i,t=line.rstrip().split(',')
            v=samples[a,path,op]
            assert len(v)==int(i) and int(t)>=0
            v.append(int(t))
    assert len(samples)==34
    for (a,path,op),v in samples.items():
        v.sort();n=len(v)
        assert n==(10000 if path.startswith('Growth') else 100000)
        def q(p):return v[math.ceil(p*n)-1]
        lat.append(dict(allocator=a,path=path,operation=op,count=n,mean=sum(v)/n,p50=q(.5),p95=q(.95),p99=q(.99),p999=q(.999),maximum=v[-1]))
    save('latency_summary',lat)
    save('timer_overhead',lat[:1])
inventory=dict(benchmark_cases=len(summary),individual_runs=len(repetitions),memory_traces=len(memory),latency_series=len(lat),
               latency_samples=sum(x['count'] for x in lat),cv_over_5pct=sum(x['ns_cv']>.05 for x in summary))
(dst/'inventory.json').write_text(json.dumps(inventory,indent=2))
print(inventory)
# Generate a short, data-backed reading guide even for a partial run.
report=['# MyCppAllocator V1 · '+manifest['run_id'],'',f"CPU {manifest['cpu']} · {manifest['head']} · {manifest['status']}",
        '',str(inventory),'','## Results by group','']
for g,status in manifest['groups'].items():report.append(f'- {g} — {status}')
report+=['',*manifest['failures'],'','Case values are medians across repetitions. CV is sample SD / mean. Event rows use the inner clock, including timer overhead. B6 values cover a workload.','',
         '|Case|Metric|Unit|Median ns|CV|','|---|---|---|---:|---:|']
for d in summary:
    g,a,m,w,n=[d[k] for k in ['group','allocator','mode','workload','n']]
    if ((g=='B1' and ((w in ['Fixed64A8','Random','ShuffledUniform','Uniform'] and m=='Interleaved') or (w=='Mixed' and m=='Churn' and n=='4096')))
        or (g=='B2' and n in ['1','1024'] and 'Lookup' in w)
        or (g=='B3' and a=='Direct')
        or (g=='B4' and (m=='Construct' or (m=='Interleaved' and w=='Random')))
        or (g=='B5' and m=='Cold' and w=='Fixed512A64' and n=='16')
        or (g=='B6' and (w=='Vector' and n=='1024' or w=='String' and n=='8'))):
        report.append(f"|{d['benchmark_name']}|{d['metric']}|{d['unit']}|{d['ns_median']:.2f}|{d['ns_cv']:.2%}|")
if memory:
    report+=['','## Tracked storage (bytes at full batch and after FIFO drain)','',
             '|Arm|Trace|Requested|Peak|Retained|After release|Fragmentation rate|','|---|---|---:|---:|---:|---:|---:|']
    for d in memory:
        if d['mode']=='Batch' and d['n']=='4096' and d['workload'] in ['Mixed','Random']:
            report.append('|{allocator}|{workload}|{requested}|{peak}|{retained}|{after_release}|{fragmentation_rate}|'.format(**d))
if lat:
    report+=['','## Single-operation wall time (ns, no subtraction)','',
             '|Arm|Path|Event|Count|P50|P95|P99|P99.9|Max|','|---|---|---|---:|---:|---:|---:|---:|---:|']
    for d in lat:report.append('|{allocator}|{path}|{operation}|{count}|{p50}|{p95}|{p99}|{p999}|{maximum}|'.format(**d))
report+=['','## Interpretation','',
'Use matched rows in processed/comparison_summary.csv. Values above 1 favor the candidate. Recheck rows in processed/retest.csv before relying on small differences. See [methods and limitations](source_snapshot/benchmarks/README.md) and the [V1 study](source_snapshot/benchmarks/size_class_allocator/v1/README.md) for denominators and controls.']
(r/'REPORT.md').write_text('\n'.join(report)+'\n')

recheck=dst/'recheck.csv'
isolated=dst/'isolated_B4.csv'
if recheck.exists():
    more=read(recheck)
    report+=['','## Independent rechecks','',f"{len(more)} cases, five extra runs per case. See processed/recheck.csv. Original data retained separately.",'',
             '|Case|Original ns|Second pass ns|Second CV|','|---|---:|---:|---:|']
    for x in more:report.append(f"|{x['case']}|{float(x['original_ns']):.2f}|{float(x['recheck_ns']):.2f}|{float(x['recheck_cv']):.2%}|")
if isolated.exists():
    report+=['','## B4 sensitivity at 64 classes','',
             '|Arm|Within group, µs|Isolated process, µs|Isolated CV|','|---|---:|---:|---:|']
    for x in read(isolated):
        arm=x['arm']
        formal=index['B4/'+arm+'/Activate/Classes/64']['ns_median']
        report.append(f"|{arm}|{formal/1000:.3f}|{float(x['median_ns'])/1000:.3f}|{float(x['cv']):.2%}|")
if (r/'observations.md').exists():
    report.insert(1,(r/'observations.md').read_text())
(r/'REPORT.md').write_text('\n'.join(report)+'\n')
