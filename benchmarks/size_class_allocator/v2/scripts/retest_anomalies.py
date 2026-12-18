"""Retest anomalous lifecycle/cold cases and the mixed-churn tail with original Release binaries."""
import csv
import datetime as dt
import gzip
import hashlib
import json
import os
from pathlib import Path
import random
import re
import shutil
import subprocess as sp
import sys
r=Path(sys.argv[1]).resolve()
manifest=json.loads((r/"manifest.json").read_text())
cpu=manifest["settings"]["cpu"]
assert cpu in os.sched_getaffinity(0) and os.geteuid()!=0
assert not (r/"supplemental_manifest.json").exists()
for line in (r/"environment/source.sha256").read_text().splitlines():
    h,p=line.split("  ",1)
    assert hashlib.sha256((r/"source_snapshot"/p).read_bytes()).hexdigest()==h,p
os.environ.update(TMPDIR=str(r/"tmp"),PYTHONDONTWRITEBYTECODE="1")
with (r/"experiment_matrix.csv").open() as f:matrix=list(csv.DictReader(f))
speed=[x for x in matrix if x["group"]=="B4" or
       (x["group"]=="B3" and x["arm"].startswith(("V1","V2")) and
        (x["mode"]=="Cold" or x["mode"]=="Batch" and x["workload"]=="MixedAlignment" and x["n"]=="4096"))]
lat=[x for x in matrix if x["group"]=="B3Latency" and (x["workload"]=="MixedBypass" or x["mode"]=="Empty")]
state=dict(speed_cases=[x["case"] for x in speed],latency_cases=[x["case"] for x in lat],repetitions=5,
           started=dt.datetime.now().astimezone().isoformat(),failures=[])
def save():
    (r/"supplemental_manifest.json").write_text(json.dumps(state,indent=2))
save()
def exe(x):
    return str(r/"build/release/bench/bin"/(x["app"]+"_v"+x["version"]))
def record(tag):
    with (r/"environment/load.txt").open("a") as f:
        print(tag,dt.datetime.now().astimezone().isoformat(),Path("/proc/loadavg").read_text().strip(),file=f)
def execute(argv,out):
    with (r/"logs/targeted-retest.log").open("a") as log:
        print(" ".join(argv),file=log,flush=True)
        with out.open("wb") as dest:sp.run(argv,stdout=dest,stderr=log,check=True)
for rep in range(1,6):
    print(f"targeted repetition {rep}/5",flush=True)
    record("targeted "+str(rep))
    order=speed+lat
    random.Random(880+rep).shuffle(order)
    for x in order:
        k=x["case"].replace("/","__")
        prefix=["taskset","-c",str(cpu),exe(x)]
        try:
            if x["group"]=="B3Latency":
                path=r/"raw/latency"/f"retest{rep:02d}_{k}.csv.gz"
                assert not path.exists()
                temp=r/"tmp"/f"retest{rep:02d}_{k}.csv"
                execute(prefix+[x["arm"],x["mode"],x["workload"],x["n"],str(manifest["settings"]["samples"])],temp)
                with temp.open("rb") as f,gzip.open(path,"wb") as out:shutil.copyfileobj(f,out)
                temp.unlink()
            else:
                path=r/"raw/speed"/f"targeted_{rep:02d}_{k}.json"
                assert not path.exists()
                execute(prefix+["--benchmark_filter=^"+re.escape(x["case"])+"$","--benchmark_repetitions=1",
                                f"--benchmark_min_time={manifest['settings']['min_time']}s",
                                "--benchmark_out_format=json","--benchmark_out="+str(path)],r/"tmp"/"targeted_stdout.txt")
                row=json.loads(path.read_text())["benchmarks"][0]
                assert row["name"]==x["case"] and not row.get("error_occurred")
        except Exception as e:
            state["failures"].append(dict(case=x["case"],repetition=rep,error=str(e)));save()
state["finished"]=dt.datetime.now().astimezone().isoformat()
save()
sys.exit(bool(state["failures"]))
