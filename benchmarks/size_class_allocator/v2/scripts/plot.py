"""Recreate figures from processed run data. Requires NumPy and Matplotlib."""
import csv
from collections import defaultdict
from pathlib import Path
import argparse
import json
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument("output",type=Path,help="Run directory, or destination directory with --published")
parser.add_argument("--published",action="store_true",help="Read the published CSV files next to scripts/")
args=parser.parse_args()
r=args.output
out=r/"figures"
out.mkdir(parents=True,exist_ok=True)
published=args.published
data=Path(__file__).resolve().parent.parent/"data" if published else r/"processed"
settings=json.loads(((data if published else r)/"manifest.json").read_text())["settings"]
cpu_info=data/"environment.txt" if published else r/"environment/cpu.txt"
model=next((line.split(":",1)[1].strip() for line in cpu_info.read_text().splitlines()
            if line.startswith("Model name:")),"See run environment")
host=f"{model}  ·  CPU {settings['cpu']}  ·  Release  ·  {settings['repetitions']} processes per formal case"
def read(name):
    path=data/(name+".csv")
    if not path.exists(): return []
    with path.open() as f:return list(csv.DictReader(f))
colors={"V1Arithmetic":"#2073b2","V2Piecewise":"#df8a27","V2Bitwise":"#9464bb","V2LUT":"#138c78",
        "V1":"#2073b2","V2":"#138c78","V1Direct":"#2073b2","V2Direct":"#138c78",
        "V1PMR":"#72a8ce","V2PMR":"#68b8a7","StdPool":"#df8a27","NewDelete":"#a45070"}
plt.rcParams.update({"font.size":9,"axes.spines.right":False,"axes.spines.top":False,
                     "axes.axisbelow":True,"figure.facecolor":"#fafbfc","axes.titleweight":"bold"})
speed=[x for x in read("benchmark_summary") if x["phase"]=="formal"]
index={x["case"]:x for x in speed}
def figure(title,rows,cols,scope="Median across processes"):
    fig,axes=plt.subplots(rows,cols,figsize=(6.4*cols,3.9*rows+1.2),layout="constrained",squeeze=False)
    fig.suptitle(title+"\n"+host+"\n"+scope,fontsize=12,fontweight="bold",linespacing=1.45)
    return fig,list(axes.flat)
def finish(fig,name):
    for a in fig.axes:
        if name!="overview" or a==fig.axes[1]:a.grid(axis="y",alpha=.2)
        if not a.get_legend() and a.get_legend_handles_labels()[0]:a.legend(fontsize=8)
    fig.savefig(out/(name+".png"),dpi=150);plt.close(fig)
def bars(a,title,labels,series,y,log=False):
    x=np.arange(len(labels));width=.82/len(series)
    for i,(arm,values) in enumerate(series.items()):
        a.bar(x+(i-(len(series)-1)/2)*width,values,width*.94,label=arm,color=colors.get(arm))
    a.set_xticks(x,labels,rotation=20 if len(labels)>3 else 0,ha="right" if len(labels)>3 else "center")
    a.set(title=title,ylabel=y+(" (log scale)" if log else ""))
    if log:a.set_yscale("log")
    lo,hi=a.get_ylim()
    pad=.28 if len(series)>4 else .15
    a.set_ylim(lo,hi*(hi/lo)**pad if log else hi*(1+pad))
    a.legend(loc="upper center",ncol=3 if len(series)>4 else len(series),fontsize=8,frameon=False)
def val(k,field="ns_median"):
    return float(index[k][field]) if k in index else np.nan
mapping=["V1Arithmetic","V2Piecewise","V2Bitwise","V2LUT"]
fig,ax=figure("B1 | Index mapping · independently repeated CPU measurements",2,2)
for i,scope in enumerate(["Pure","Full"]):
    labels=["Fixed64A8","Sequential","Shuffled","Random8","Skewed","MixedAlignment"]
    if scope=="Full":labels+=["MixedBypass"]
    bars(ax[i],scope,labels,{a:[val(f"B1/{a}/{scope}/{w}/4096") for w in labels] for a in mapping},"CPU ns / mapping")
perf={(x["case"],x["event"]):float(x["per_op_median"]) for x in read("perf_summary") if int(x["valid_records"])}
for i,e in enumerate(["cycles","instructions"],2):
    labels=["Pure Random8","Full Random8","Pure MixedAlignment","Full MixedAlignment"]
    if not perf:
        ax[i].text(.5,.5,"Perf counters unavailable",ha="center",va="center",transform=ax[i].transAxes)
        continue
    bars(ax[i],e+" · separate perf run",labels,
         {a:[perf.get((f"B1/{a}/{s.split()[0]}/{s.split()[1]}/4096",e),np.nan) for s in labels] for a in mapping},e+" / mapping")
finish(fig,"B1_mapping")
memory=read("memory_summary")
workloads=["Fixed64A8","Uniform","Random8","Skewed","MixedAlignment","MixedBypass"]
for metric,name,title in [("utilization","B2_utilization","Requested bytes / outstanding upstream bytes"),
                          ("fragmentation_rate","B2_fragmentation","Unused bytes within live blocks / live block bytes")]:
    fig,ax=figure("B2 | "+title,2,3,"Full batch · deterministic snapshots")
    for a,w in zip(ax,workloads):
        for ver in ["V1","V2"]:
            rows=sorted((x for x in memory if x["mode"]=="Batch" and x["phase"]=="full" and x["workload"]==w and x["version"]==ver),key=lambda x:int(x["n"]))
            a.plot([int(x["n"]) for x in rows],[float(x[metric])*100 for x in rows],marker="o" if ver=="V1" else "s",linestyle="--" if ver=="V1" else "-",label=ver,color=colors[ver],alpha=.85)
        a.set(title=w,xlabel="Live objects",ylabel="%",xscale="log")
        a.set_ylim(0,105 if metric=="utilization" else 17)
        a.set_xticks([16,64,256,1024,4096,16384],["16","64","256","1,024","4,096","16,384"])
    finish(fig,name)
fig,ax=figure("B2 | Capacity and pool occupancy · full batch",2,2,"Deterministic snapshots")
for a,w,metric,title in [(ax[0],"Random8","outstanding","Random8 · outstanding"),
                          (ax[1],"MixedAlignment","outstanding","MixedAlignment · outstanding"),
                          (ax[2],"MixedAlignment","active_pools","MixedAlignment · active pools"),
                          (ax[3],"MixedAlignment","chunk_count","MixedAlignment · chunk count")]:
    for ver in ["V1","V2"]:
        rows=sorted((x for x in memory if x["mode"]=="Batch" and x["phase"]=="full" and x["workload"]==w and x["version"]==ver),key=lambda x:int(x["n"]))
        a.plot([int(x["n"]) for x in rows],[int(x[metric])/(1024 if metric=="outstanding" else 1) for x in rows],marker="o" if ver=="V1" else "s",linestyle="--" if ver=="V1" else "-",label=ver,color=colors[ver],alpha=.85)
    a.set(title=title,xlabel="Live objects",ylabel="KiB" if metric=="outstanding" else "Count",xscale="log")
    a.set_xticks([16,64,256,1024,4096,16384],["16","64","256","1,024","4,096","16,384"])
    a.set_ylim(bottom=0,top=a.get_ylim()[1]*1.13)
    a.legend(loc="upper center",ncol=2,fontsize=8,frameon=False)
finish(fig,"B2_capacity")
fig,ax=figure("B3 | Allocation and return · matched pair costs",2,2)
arms=["V1Direct","V2Direct","V1PMR","V2PMR","StdPool","NewDelete"]
specs=[("Interleaved",["Fixed64A8","Uniform","Random8","Skewed","MixedAlignment"],[4096]*5),
       ("Cold",["Fixed64A8","MixedAlignment","MixedAlignment","Skewed"],[4096,256,4096,1024]),
       ("Batch",["Fixed64A8","MixedAlignment","MixedAlignment","Skewed"],[4096,256,4096,1024]),
       ("Churn",["MixedAlignment","MixedAlignment","Skewed","MixedBypass","MixedBypass"],[256,4096,1024,256,4096])]
for a,(m,ws,ns) in zip(ax,specs):
    labels=[w if m=="Interleaved" else f"{w}\n{n}" for w,n in zip(ws,ns)]
    bars(a,m,labels,{arm:[val(f"B3/{arm}/{m}/{w}/{n}") for w,n in zip(ws,ns)] for arm in arms},"CPU ns / pair")
finish(fig,"B3_allocation")
lat={x["case"]:x for x in read("latency_summary") if x["phase"]=="formal"}
hist=defaultdict(list)
for x in read("latency_histograms"):
    if x["phase"]=="formal":hist[x["case"]].append((int(x["ns"]),int(x["count"])))
fig,ax=figure("B3 | Single pair latency",2,2,"Pooled samples · nearest rank, clock included")
for i,(m,w,n) in enumerate([("Interleaved","MixedAlignment",4096),("Churn","MixedBypass",4096)]):
    a=ax[i]
    for arm in arms:
        h=sorted(hist[f"B3Latency/{arm}/{m}/{w}/{n}"])
        xx,counts=zip(*h);N=sum(counts)
        a.step(xx,(N-np.cumsum(counts))/N,where="post",label=arm,color=colors[arm])
    a.set(title=f"{m} {w} · CCDF",xlabel="Wall ns / pair",ylabel="P(T > x)",xscale="log",yscale="log")
    bars(ax[i+2],f"{m} {w} · percentiles",["P50","P95","P99","P99.9"],
         {arm:[float(lat[f"B3Latency/{arm}/{m}/{w}/{n}"][p]) for p in ["p50","p95","p99","p999"]] for arm in arms},"Wall ns / pair")
finish(fig,"B3_latency")
fig,ax=figure("B4 | Lifecycle event intervals · setup outside clock",1,2,"Median of process means")
for a,spec in zip(ax,[[("Construct","Empty",0),("Destroy","Empty",0),("Release","Empty",0)],
                      [("Release","Uniform",256),("Release","MixedAlignment",4096),("Release","AllClasses",None),("Destroy","AllClasses",None)]]):
    bars(a,"Empty" if a==ax[0] else "Activated pools · native AllClasses 64 vs 20",
         [f"{m}\n{w}" for m,w,n in spec],
         {v:[val(f"B4/{v}Direct/{m}/{w}/{n if n is not None else 64 if v=='V1' else 20}") for m,w,n in spec] for v in ["V1","V2"]},"Wall ns / event",a==ax[1])
finish(fig,"B4_lifecycle")
fig,ax=figure("B5 | PMR container lifecycle and steady reuse · identical types",2,2)
for a,kind in zip(ax,["Vector","List","Map","String"]):
    keys=[(x["mode"],x["n"]) for x in speed if x["group"]=="B5" and x["workload"]==kind and x["arm"]=="V1PMR"]
    bars(a,kind,[f"{m}\n{n}" for m,n in keys],
         {arm:[val(f"B5/{arm}/{m}/{kind}/{n}") for m,n in keys] for arm in arms[2:]},"CPU ns / workload",kind in ("Vector","String"))
finish(fig,"B5_containers")

targeted={x["case"]:float(x["ns_median"]) for x in read("benchmark_summary") if x["phase"]=="targeted"}
if targeted:
    fig,ax=figure("Sensitivity | Formal versus targeted fresh-process retest",2,2)
    for a,mode,workload,n in [(ax[0],"Cold","MixedAlignment",256),(ax[1],"Cold","MixedAlignment",4096),
                              (ax[2],"Cold","Skewed",1024)]:
        keys={arm:f"B3/{arm}/{mode}/{workload}/{n}" for arm in ["V1Direct","V2Direct"]}
        bars(a,f"{mode} {workload} · N={n}",["Formal","Targeted"],{arm:[val(k),targeted[k]] for arm,k in keys.items()},"CPU ns / pair")
    keys={v:f"B4/{v}Direct/Destroy/AllClasses/{64 if v=='V1' else 20}" for v in ["V1","V2"]}
    bars(ax[3],"All native classes · Destroy 64 vs 20",["Formal","Targeted"],
         {v:[val(k),targeted[k]] for v,k in keys.items()},"Wall ns / event",True)
    finish(fig,"sensitivity")

# All four panels share the same host. Only the lower row uses CPU timing.
fig,ax=figure("Grouped size classes | V1 and V2 on matched traces",2,2,
              "Upper row: deterministic storage    ·    Lower row: median CPU time")
def horizontal(a,title,keys,values,unit,fmt,labels=None):
    y=np.arange(len(keys))
    bars=a.barh(y,values,height=.6,color=[colors[k] for k in keys])
    a.set_yticks(y,labels or keys)
    a.invert_yaxis()
    a.bar_label(bars,labels=[format(x,fmt) for x in values],padding=5,fontsize=10)
    a.set(xlim=(0,max(values)*1.22),xlabel=unit,title=title)
    a.grid(axis="x",alpha=.18)
versions=["V1","V2"]
full={(x["version"],int(x["n"])):x for x in memory
      if x["mode"]=="Batch" and x["phase"]=="full" and x["workload"]=="MixedAlignment"}
horizontal(ax[0],"Allocator instance",versions,[int(full[v,256]["static_bytes"]) for v in versions],
           "sizeof(SizeClassAllocator) in bytes",",d",[f'{v} · {full[v,256]["class_count"]} pools' for v in versions])
ns=[16,64,256,1024,4096,16384]
for v in versions:
    ax[1].plot(range(6),[100*float(full[v,n]["utilization"]) for n in ns],marker="o" if v=="V1" else "s",
               color=colors[v],lw=2.4,label=v,linestyle="--" if v=="V1" else "-")
ax[1].set(title="MixedAlignment · full batch",ylabel="Requested / upstream (%)",xlabel="Live objects",
          xticks=range(6),xticklabels=[f"{n:,}" for n in ns],ylim=(0,103))
horizontal(ax[2],"Random8 · full mapping",mapping,[val(f"B1/{k}/Full/Random8/4096") for k in mapping],
           "CPU ns / mapping",".3f",["V1 Arithmetic","V2 Piecewise","V2 Bitwise","V2 LUT"])
horizontal(ax[3],"MixedAlignment · warm interleaved",arms[2:],
           [val(f"B3/{k}/Interleaved/MixedAlignment/4096") for k in arms[2:]],"CPU ns / pair",".3f")
finish(fig,"overview")

breakdown={(x["version"],int(x["n"])):x for x in read("memory_breakdown") if x["workload"]=="MixedAlignment"}
if breakdown:
    fig,axes=figure("B2 | MixedAlignment · where the upstream bytes go",2,2,
                    "Full batch, identical across repeats    ·    Separate scales per panel")
    parts=[("requested_B","Requested","#557993"),("fragmentation_B","Rounding","#d46b41"),
           ("unused_chunk_B","Unused chunk capacity","#eabd52")]
    for col,n in enumerate((256,16384)):
        for row in range(2):
            a=axes[row*2+col]
            bottom=np.zeros(2)
            for field,label,color in parts[row:]:
                values=np.array([int(breakdown[v,n][field]) for v in versions])
                a.bar(versions,values/1024,bottom=bottom/1024,width=.55,label=label,color=color)
                bottom+=values
            for i,b in enumerate(bottom):
                a.annotate(f"{b:,.0f} B",(i,b/1024),xytext=(0,5),textcoords="offset points",ha="center",weight="bold")
            a.set(title=f"N = {n:,}  ·  "+("Upstream total" if not row else "Bytes above request"),
                  ylabel="KiB",ylim=(0,max(bottom)/1024*1.28))
            a.legend(loc="upper center",ncol=3,fontsize=8,frameon=False)
    finish(fig,"B2_breakdown")

conditions={(x["phase"],x["arm"],x["group"]):x for x in read("conditional_latency")}
if conditions:
    for metric,groups,title,name in [
        ("p99",["P->P","P->U","U->P","U->U"],"P99 by return → allocation","B3_transitions"),
        ("p50",["0-99","100-199","200-299","300+"],"P50 by inferred search position","B3_search")]:
        fig,axes=figure("B3 | MixedBypass churn · "+title,1,2,
                        "4,096 live slots    ·    Nearest rank within each group, clock included")
        for a,phase in zip(axes,["formal","retest"]):
            total=sum(int(conditions[phase,"V1Direct",g]["count"]) for g in groups)
            x=np.arange(len(groups))
            for i,arm in enumerate(["V1Direct","V2Direct","StdPool"]):
                values=[int(conditions[phase,arm,g][metric]) for g in groups]
                series=a.bar(x+(i-1)*.26,values,width=.245,color=colors[arm],label=arm)
                a.bar_label(series,padding=2,fontsize=8)
            labels=[g.replace("->"," → ")+"\n"+conditions[phase,"V1Direct",g]["share_pct"]+"%" for g in groups]
            a.set_xticks(x,labels)
            a.set(title=("Formal" if phase=="formal" else "Targeted retest")+f"  ·  {total:,} samples per arm",
                  ylabel=metric.upper()+" wall ns / replacement",
                  xlabel=("P = pooled, U = bypass  ·  share of all replacements" if metric=="p99"
                          else "V1 / V2 index from 0  ·  StdPool matched only  ·  % of all replacements"),
                  ylim=(0,a.get_ylim()[1]*1.23))
            a.legend(loc="upper center",ncol=3,fontsize=8,frameon=False)
        limit=max(a.get_ylim()[1] for a in axes)
        for a in axes:a.set_ylim(0,limit)
        finish(fig,name)
