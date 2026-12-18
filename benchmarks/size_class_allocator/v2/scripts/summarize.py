"""Derive statistics from preserved raw records. Requires only Python standard library."""
import csv
import gzip
import json
import math
from collections import Counter,defaultdict
from pathlib import Path
import statistics as st
import sys
r=Path(sys.argv[1]).resolve()
out=r/"processed"
out.mkdir(exist_ok=True)
def read(path):
    with path.open() as f:return list(csv.DictReader(f))
def save(name,rows):
    if not rows:return
    keys=list(dict.fromkeys(k for row in rows for k in row))
    with (out/(name+".csv")).open("w") as f:
        w=csv.DictWriter(f,keys,restval="N/A");w.writeheader();w.writerows(rows)
def stats(xs,prefix=""):
    mean=st.mean(xs);sd=st.stdev(xs) if len(xs)>1 else 0
    return {prefix+k:v for k,v in dict(mean=mean,median=st.median(xs),sd=sd,cv=sd/mean if mean else "N/A",minimum=min(xs),maximum=max(xs)).items()}
matrix={x["case"]:x for x in read(r/"experiment_matrix.csv")}
settings=json.loads((r/"manifest.json").read_text())["settings"]
reps=[];by=defaultdict(list)
for p in sorted((r/"raw/speed").glob("*.json")):
    phase,rep,*name=p.stem.split("_",2)
    doc=json.loads(p.read_text())
    for x in doc["benchmarks"]:
        if x.get("run_type")!="iteration":continue
        k=x["name"]
        z=matrix[k]
        factor=dict(ns=1,us=1e3,ms=1e6,s=1e9)[x["time_unit"]]
        cpu=x["cpu_time"]*factor/x["units"]
        wall=x["real_time"]*factor/x["units"]
        d=dict(phase=phase,repetition=int(rep),**z,iterations=x["iterations"],units=x["units"],
               cpu_ns=cpu,wall_ns=wall,ns=x.get("event_ns",cpu),loadavg=doc["context"].get("load_avg","N/A"))
        if z["metric"]=="cpu_ns":d["units_per_second"]=1e9/cpu
        for key in ["active_classes","static_bytes","alloc_calls","buckets","max_load_factor","rehash"]:
            if key in x:d[key]=x[key]
        reps.append(d);by[phase,k].append(d)
save("speed_repetitions",reps)
summary=[]
for (phase,k),rows in sorted(by.items()):
    d=dict(phase=phase,**matrix[k],repetitions=len(rows),units=rows[0]["units"])
    for field in ["ns","cpu_ns","wall_ns","units_per_second"]:
        if field in rows[0]:d.update(stats([x[field] for x in rows],field+"_"))
    for key in ["active_classes","static_bytes","alloc_calls","buckets","max_load_factor","rehash"]:
        if key in rows[0]:
            vals={x[key] for x in rows}
            d[key]=next(iter(vals)) if len(vals)==1 else str(sorted(vals))
    summary.append(d)
save("benchmark_summary",summary)
lookup={(d["phase"],d["case"]):d for d in summary}
comparisons=[]
for d in summary:
    arm=d["arm"];k=d["case"];phase=d["phase"]
    other=[]
    if arm=="V2LUT":other=[k.replace("/V2LUT/","/"+a+"/") for a in ["V1Arithmetic","V2Piecewise","V2Bitwise"]]
    elif arm in ["V2Direct","V2PMR"]:
        key=k.replace("/V2","/V1")
        if d["workload"]=="AllClasses":key=key.rsplit("/",1)[0]+"/64"
        other=[key]
    for b in other:
        if (phase,b) not in lookup:continue
        base=lookup[phase,b]
        comparisons.append(dict(phase=phase,group=d["group"],case=k,baseline=b,unit=d["unit"],metric=d["metric"],
            baseline_ns=base["ns_median"],candidate_ns=d["ns_median"],speedup=base["ns_median"]/d["ns_median"],
            baseline_cv=base["ns_cv"],candidate_cv=d["ns_cv"],
            baseline_repetitions=base["repetitions"],candidate_repetitions=d["repetitions"]))
save("comparison_summary",comparisons)

perf_rows=[];perf_by=defaultdict(list)
for p in sorted((r/"raw/perf").glob("*.stat")):
    rep,name=p.stem.split("_",1);k=name.replace("__","/")
    opfile=p.with_suffix(".txt")
    if not opfile.exists():continue
    try:ops=int(opfile.read_text().strip().split(",")[-1])
    except ValueError:continue
    for line in p.read_text().splitlines():
        parts=line.split(";")
        if len(parts)<5 or not parts[0].strip() or parts[0].startswith("#"):continue
        count,event,runpct=parts[0].strip(),parts[2],parts[4]
        metric=event.split("/")[1] if "/" in event else event.split(":")[0]
        try:value=float(count);pct=float(runpct);per_op=value/ops
        except ValueError:value="N/A";pct="N/A";per_op="N/A"
        d=dict(case=k,repetition=int(rep[1:]),event=metric,selector=event,count=value,operations=ops,running_percent=pct,per_op=per_op)
        perf_rows.append(d);perf_by[k,metric].append(d)
save("perf_repetitions",perf_rows)
perf_summary=[]
for (k,event),rows in sorted(perf_by.items()):
    valid=[x for x in rows if isinstance(x["per_op"],float) and x["running_percent"]>=90]
    d=dict(case=k,event=event,records=len(rows),valid_records=len(valid))
    if valid:
        d.update(stats([x["per_op"] for x in valid],"per_op_"))
        d["min_running_percent"]=min(x["running_percent"] for x in valid)
    perf_summary.append(d)
save("perf_summary",perf_summary)

memory_rows=[];memory_by=defaultdict(list)
for p in sorted((r/"raw/memory").glob("*.csv")):
    rep=int(p.stem.split("_")[0][1:])
    for x in read(p):
        x["repetition"]=rep
        for key in ["requested","live_block","fragmentation_bytes","outstanding","peak","chunk_count","chunk_bytes",
                    "pooled_block","unpooled_block","upstream_calls","upstream_frees","active_pools","live_classes",
                    "pooled_objects","unpooled_objects","static_bytes","n","step"]:
            x[key]=int(x[key])
        assert x["fragmentation_bytes"]==x["live_block"]-x["requested"]
        assert x["pooled_block"]+x["unpooled_block"]==x["live_block"]
        assert x["chunk_bytes"]+x["unpooled_block"]==x["outstanding"]
        x["fragmentation_rate"]=x["fragmentation_bytes"]/x["live_block"] if x["live_block"] else "N/A"
        x["utilization"]=x["requested"]/x["outstanding"] if x["outstanding"] else "N/A"
        if x["phase"]=="released":
            assert x["outstanding"]==x["active_pools"]==x["chunk_count"]==x["live_block"]==0
            assert x["upstream_calls"]==x["upstream_frees"]
        memory_rows.append(x)
        memory_by[tuple(x[k] for k in ["version","mode","workload","n","phase","step"])].append(x)
save("memory_repetitions",memory_rows)
memory=[]
for key,rows in sorted(memory_by.items()):
    d={k:v for k,v in rows[0].items() if k!="repetition"}
    d["repetitions"]=len(rows)
    d["identical"]=all(all(v==y[k] for k,v in d.items() if k not in ["repetitions","identical"]) for y in rows)
    # Deterministic allocation accounting. Preserve deviations as individual rows.
    assert d["identical"],key
    memory.append(d)
save("memory_summary",memory)
mem_idx={tuple(d[k] for k in ["version","mode","workload","n","phase","step"]):d for d in memory}
mem_comp=[]
for x in memory:
    if x["version"]!="V2":continue
    key=tuple(x[k] for k in ["mode","workload","n","phase","step"])
    if ("V1",*key) not in mem_idx:continue
    b=mem_idx["V1",*key]
    assert x["requested"]==b["requested"] and x["unpooled_objects"]==b["unpooled_objects"]
    d=dict(zip(["mode","workload","n","phase","step"],key),requested=x["requested"])
    for metric in ["static_bytes","active_pools","live_classes","live_block","fragmentation_bytes","fragmentation_rate",
                   "outstanding","peak","chunk_count","chunk_bytes","upstream_calls","utilization"]:
        d["v1_"+metric]=b[metric];d["v2_"+metric]=x[metric]
    d["outstanding_ratio_v2_over_v1"]=x["outstanding"]/b["outstanding"] if b["outstanding"] else "N/A"
    mem_comp.append(d)
save("memory_comparison",mem_comp)

def percentile(hist,p):
    n=sum(hist.values());target=math.ceil(p*n);seen=0
    for value,count in sorted(hist.items()):
        seen+=count
        if seen>=target:return value
    raise ValueError("empty sample")
def dist(hist):
    n=sum(hist.values())
    return dict(count=n,mean=sum(x*c for x,c in hist.items())/n,p50=percentile(hist,.5),p95=percentile(hist,.95),
                p99=percentile(hist,.99),p999=percentile(hist,.999),maximum=max(hist))
lat_reps=[];histograms=defaultdict(Counter);lat_by=defaultdict(list)
for p in sorted((r/"raw/latency").glob("*.csv.gz")):
    prefix,k=p.name.removesuffix(".csv.gz").split("_",1);k=k.replace("__","/")
    phase="retest" if prefix.startswith("retest") else "formal"
    rep=int(prefix[6:] if phase=="retest" else prefix[1:])
    h=Counter()
    with gzip.open(p,"rt") as f:
        assert next(f).strip()=="sample,ns"
        for i,line in enumerate(f):
            index,ns=map(int,line.split(","))
            assert index==i and ns>=0
            h[ns]+=1
    assert sum(h.values())==settings["samples"]
    d=dict(phase=phase,repetition=rep,**matrix[k],**dist(h))
    lat_reps.append(d);histograms[phase,k].update(h);lat_by[phase,k].append(d)
save("latency_repetitions",lat_reps)
lat=[];hist_rows=[]
for (phase,k),h in sorted(histograms.items()):
    rows=lat_by[phase,k]
    d=dict(phase=phase,**matrix[k],repetitions=len(rows),**dist(h))
    for field in ["mean","p50","p95","p99","p999"]:
        d.update(stats([x[field] for x in rows],field+"_run_"))
    lat.append(d)
    hist_rows.extend(dict(phase=phase,case=k,ns=x,count=n) for x,n in sorted(h.items()))
save("latency_summary",lat)
save("latency_histograms",hist_rows)
inventory=dict(formal_speed_cases=sum(d["phase"]=="formal" for d in summary),formal_speed_repetitions=sum(d["phase"]=="formal" for d in reps),
               retest_speed_cases=sum(d["phase"]=="retest" for d in summary),retest_speed_repetitions=sum(d["phase"]=="retest" for d in reps),
               targeted_speed_cases=sum(d["phase"]=="targeted" for d in summary),targeted_speed_repetitions=sum(d["phase"]=="targeted" for d in reps),
               memory_traces=sum(x["phase"]=="empty" for x in memory_rows),memory_snapshots=len(memory_rows),
               memory_distinct_conditions=sum(x["phase"]=="empty" for x in memory),
               latency_cases=sum(x["phase"]=="formal" for x in lat),
               latency_repetitions=len(lat_reps),formal_operation_samples=sum(x["count"] for x in lat_reps if x["mode"]!="Empty" and x["phase"]=="formal"),
               formal_timer_samples=sum(x["count"] for x in lat_reps if x["mode"]=="Empty" and x["phase"]=="formal"),operation_samples=sum(x["count"] for x in lat_reps if x["mode"]!="Empty"),
               timer_samples=sum(x["count"] for x in lat_reps if x["mode"]=="Empty"),
               perf_processes=len({(x["case"],x["repetition"]) for x in perf_rows}),
               perf_records=len(perf_rows),perf_valid_records=sum(x["valid_records"] for x in perf_summary))
(out/"inventory.json").write_text(json.dumps(inventory,indent=2))
print(json.dumps(inventory,indent=2))
