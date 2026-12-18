"""Independent-process V1/V2 experiment runner. Start from the repository root."""
import argparse
import csv
import datetime as dt
import gzip
import hashlib
import io
import json
import os
from pathlib import Path
import random
import re
import shutil
import statistics as st
import subprocess as sp
import sys
import tarfile

HERE=Path(__file__).resolve().parent.parent
ROOT=Path.cwd()
p=argparse.ArgumentParser()
p.add_argument("--cpu",type=int,default=20)
p.add_argument("--repetitions",type=int,default=5)
p.add_argument("--min-time",type=float,default=.1)
p.add_argument("--samples",type=int,default=100000)
p.add_argument("--perf-passes",type=int,default=16384)
p.add_argument("--snapshot",type=Path)
p.add_argument("--smoke",action="store_true")
p.add_argument("--output-root",type=Path,default=Path("build/benchmarks/v2"))
args=p.parse_args()
if args.cpu not in os.sched_getaffinity(0) or os.geteuid()==0:
    sys.exit("Select an allowed logical CPU and run without root.")
if args.repetitions<5 or args.min_time<.05 or args.samples<100000 or args.perf_passes<8192:
    sys.exit("Use at least five processes, 0.05 s, 100000 samples and 8192 perf passes.")
base=args.output_root.resolve()
run=base/"results"/dt.datetime.now(dt.timezone.utc).strftime("%Y%m%dT%H%M%S_%fZ")
run.mkdir(parents=True)
print("RUN",run,flush=True)
for sub in ["raw/speed","raw/perf","raw/latency","raw/memory","logs","environment","assembly","processed","figures"]:
    (run/sub).mkdir(parents=True)
tmp=run/"tmp"
tmp.mkdir()
os.environ.update(TMPDIR=str(tmp),XDG_CACHE_HOME=str(tmp/"cache"),MPLCONFIGDIR=str(tmp/"mpl"),
                  PYTHONDONTWRITEBYTECODE="1",GIT_OPTIONAL_LOCKS="0",ASAN_OPTIONS="detect_leaks=1",
                  UBSAN_OPTIONS="halt_on_error=1")
pin=["taskset","-c",str(args.cpu)]
src=run/"source_snapshot"
logs=run/"logs"
raw=run/"raw"
manifest=dict(settings={k:str(v) if isinstance(v,Path) else v for k,v in vars(args).items()},
              groups={},failures=[],started=dt.datetime.now().astimezone().isoformat())
def save():
    (run/"manifest.json").write_text(json.dumps(manifest,indent=2))
def log(message):
    line=dt.datetime.now().astimezone().isoformat()+" "+message
    print(line,flush=True)
    with (logs/"progress.log").open("a") as f: print(line,file=f)
def command(argv,output=None,logfile=None,required=True):
    argv=list(map(str,argv))
    with (logs/"commands.jsonl").open("a") as f:
        print(json.dumps(dict(argv=argv,output=str(output) if output else None)),file=f)
    with (logfile or logs/"commands.log").open("a") as err:
        print(" ".join(argv),file=err,flush=True)
        if output:
            with output.open("wb") as out:
                result=sp.run(argv,stdout=out,stderr=err)
        else:
            result=sp.run(argv,stdout=err,stderr=err)
        print("exit="+str(result.returncode),file=err,flush=True)
    if result.returncode and required:
        raise RuntimeError(f"exit {result.returncode}: {argv}")
    return result.returncode
def capture(argv):
    return sp.check_output(list(map(str,argv)),text=True)
def snapshot():
    if args.snapshot:
        shutil.copytree(args.snapshot.resolve(),src)
    else:
        src.mkdir()
        baseline={}
        for name,revision in [("v1","v1.0.0"),("v2","HEAD")]:
            sha=capture(["git","rev-parse",revision+"^{commit}"]).strip()
            baseline[name]=dict(commit=sha,ref=revision)
            dest=src/name
            dest.mkdir()
            if name=="v1":
                archive=sp.check_output(["git","archive",sha,"include","tests","CMakeLists.txt"])
                with tarfile.open(fileobj=io.BytesIO(archive)) as tar: tar.extractall(dest,filter="data")
            else:
                for d in ["include","tests"]:
                    shutil.copytree(ROOT/d,dest/d)
                shutil.copyfile(ROOT/"CMakeLists.txt",dest/"CMakeLists.txt")
        baseline["branch"]=capture(["git","branch","--show-current"]).strip()
        baseline["status"]=capture(["git","status","--short","-uall"])
        baseline["diff"]=capture(["git","diff","--binary"])
        baseline["cached"]=capture(["git","diff","--cached","--binary"])
        (src/"baseline.json").write_text(json.dumps(baseline,indent=2))
        shutil.copytree(HERE,src/"harness",ignore=shutil.ignore_patterns("data","figures","__pycache__"))
        shared=src/"shared"
        shutil.copytree(ROOT/"benchmarks/common",shared/"common")
        for rel in ["size_class_allocator/common/pools.hpp","size_class_allocator/v1/operations.hpp"]:
            (shared/rel).parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(ROOT/"benchmarks"/rel,shared/rel)
    manifest["baseline"]=json.loads((src/"baseline.json").read_text())
    (run/"environment/source.sha256").write_text("".join(
        hashlib.sha256(f.read_bytes()).hexdigest()+"  "+str(f.relative_to(src))+"\n"
        for f in sorted(src.rglob("*")) if f.is_file()))
def environment():
    for name,argv in {
        "cpu":["lscpu"],"topology":["lscpu","-e"],"cache":["lscpu","-C"],
        "kernel":["uname","-a"],"memory":["free","-b"],"compiler":["g++","--version"],
        "cmake":["cmake","--version"],"ninja":["ninja","--version"],"python":[sys.executable,"--version"],
        "affinity":pin+["taskset","-pc","0"],"perf_version":["perf","--version"],
        "os":["cat","/etc/os-release"]
    }.items():
        try: command(argv,output=run/"environment"/(name+".txt"),required=False)
        except FileNotFoundError as e:(run/"environment"/(name+".txt")).write_text(str(e))
    sysfs=[f"/sys/devices/system/cpu/cpu{args.cpu}/topology/thread_siblings_list",
           f"/sys/devices/system/cpu/cpu{args.cpu}/cpufreq/scaling_governor",
           f"/sys/devices/system/cpu/cpu{args.cpu}/cpufreq/scaling_cur_freq",
           f"/sys/devices/system/cpu/cpu{args.cpu}/cache/index2/shared_cpu_list",
           "/sys/devices/system/cpu/smt/active","/sys/devices/system/cpu/intel_pstate/no_turbo",
           "/proc/sys/kernel/perf_event_paranoid","/proc/sys/kernel/randomize_va_space"]
    (run/"environment/sysfs.txt").write_text("".join(f"{name}: {Path(name).read_text().strip() if Path(name).exists() else 'N/A'}\n" for name in sysfs))
    (run/"environment/allowed_cpus.txt").write_text(str(sorted(os.sched_getaffinity(0))))
def load_record(tag):
    with (run/"environment/load.txt").open("a") as f:
        print(tag,dt.datetime.now().astimezone().isoformat(),Path("/proc/loadavg").read_text().strip(),file=f)
def build():
    hint=ROOT.parent/"MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build"
    opts=["-Dbenchmark_DIR="+str(hint)] if (hint/"benchmarkConfig.cmake").is_file() and not os.environ.get("CMAKE_PREFIX_PATH") else []
    for config in ["debug","sanitized","release"]:
        logging=logs/(config+"-build.log")
        san="ON" if config=="sanitized" else "OFF"
        ctype="Release" if config=="release" else "Debug"
        for version in ["v1","v2"]:
            d=run/"build"/config/version
            command(["cmake","-S",src/version,"-B",d,"-G","Ninja","-DCMAKE_CXX_COMPILER=g++",
                     "-DCMAKE_BUILD_TYPE="+ctype,"-DBUILD_TESTING=ON","-DMYCPPALLOCATOR_ENABLE_SANITIZERS="+san],logfile=logging)
            command(["cmake","--build",d,"--parallel","2"],logfile=logging)
            command(pin+["ctest","--test-dir",d,"--output-on-failure","--no-tests=error"],
                    logfile=logs/(config+"-"+version+"-ctest.log"))
        d=run/"build"/config/"bench"
        command(["cmake","-S",src/"harness","-B",d,"-G","Ninja","-DCMAKE_CXX_COMPILER=g++","-DCMAKE_BUILD_TYPE="+ctype,
                 "-DV2_BENCH_SANITIZERS="+san,"-DV1_INCLUDE="+str(src/"v1/include"),
                 "-DV2_INCLUDE="+str(src/"v2/include"),"-DSHARED_BENCHMARKS="+str(src/"shared"),*opts],logfile=logging)
        command(["cmake","--build",d,"--parallel","2"],logfile=logging)
        if config=="release":
            shutil.copyfile(d/"compile_commands.json",run/"environment/compile_commands.json")
            cache=(d/"CMakeCache.txt").read_text()
            (run/"environment/cmake_flags.txt").write_text("\n".join(x for x in cache.splitlines()
                  if x.startswith(("benchmark_DIR:","CMAKE_CXX_FLAGS","V2_BENCH_SANITIZERS","CMAKE_BUILD_TYPE"))))
        for version in [1,2]:
            bindir=d/"bin"
            mapping=bindir/f"mapping_v{version}"
            allocator=bindir/f"allocator_bench_v{version}"
            memory=bindir/f"memory_v{version}"
            latency=bindir/f"latency_v{version}"
            validate=logs/(config+f"-v{version}-validation.log")
            command(pin+[mapping,"--validate"],logfile=validate)
            command(pin+[allocator,"--validate"],logfile=validate)
            for app in [mapping,allocator]:
                output=logs/(config+"-"+app.name+"-smoke.json")
                command(pin+[app,"--benchmark_dry_run","--benchmark_out_format=json","--benchmark_out="+str(output)],logfile=validate)
                verify_smoke(output,capture(pin+[app,"--benchmark_list_tests"]).splitlines())
            command(pin+[memory,"--smoke"],output=logs/(config+f"-v{version}-memory-smoke.csv"),logfile=validate)
            for name in capture(pin+[latency,"--list"]).splitlines():
                _,arm,mode,w,n=name.split("/")
                command(pin+[latency,arm,mode,w,n,128],output=logs/(config+"-"+safe(name)+"-smoke.csv"),logfile=validate)
        log(config+" correctness and smoke passed")
def verify_smoke(path,expected):
    rows=json.loads(path.read_text())["benchmarks"]
    assert len(rows)==len(expected)
    assert {x["name"] for x in rows}==set(expected)
    assert all(not x.get("error_occurred") and not x.get("skipped") and x["iterations"]>0 for x in rows)
def safe(name):
    return name.replace("/","__")
def binary(app,v):
    return run/"build/release/bench/bin"/f"{app}_v{v}"
def matrix():
    speed=[]
    lat=[]
    for v in [1,2]:
        for app in ["mapping","allocator_bench"]:
            exe=binary(app,v)
            for name in capture(pin+[exe,"--benchmark_list_tests"]).splitlines():
                group,arm,mode,w,n=name.split("/")
                unit="mapping" if group=="B1" else "pair" if group=="B3" else "lifecycle event" if group=="B4" else "container workload"
                metric="event_wall_ns" if group=="B4" else "cpu_ns"
                speed.append(dict(case=name,group=group,arm=arm,mode=mode,workload=w,n=int(n),unit=unit,metric=metric,app=app,version=v))
        exe=binary("latency",v)
        for name in capture(pin+[exe,"--list"]).splitlines():
            _,arm,mode,w,n=name.split("/")
            lat.append(dict(case=name,group="B3Latency",arm=arm,mode=mode,workload=w,n=int(n),unit="timer" if mode=="Empty" else "pair",metric="wall_ns",app="latency",version=v))
    assert len({x["case"] for x in speed+lat})==len(speed+lat)
    with (run/"experiment_matrix.csv").open("w") as f:
        writer=csv.DictWriter(f,speed[0].keys());writer.writeheader();writer.writerows(speed+lat)
    manifest["speed_cases"]=len(speed);manifest["latency_cases"]=len(lat)
    return speed,lat
def measure(case,repeat,phase="formal"):
    name=case["case"]
    prefix=f"{phase}_{repeat:02d}_"+safe(name)
    output=raw/"speed"/(prefix+".json")
    argv=pin+[binary(case["app"],case["version"]),"--benchmark_filter=^"+re.escape(name)+"$",
              "--benchmark_repetitions=1",f"--benchmark_min_time={args.min_time}s",
              "--benchmark_report_aggregates_only=false","--benchmark_out_format=json","--benchmark_out="+str(output)]
    command(argv,logfile=logs/"speed.log")
    rows=json.loads(output.read_text())["benchmarks"]
    assert len(rows)==1
    row=rows[0]
    assert row["name"]==name and row["iterations"]>0 and not row.get("error_occurred")
    units=4096 if case["group"]=="B1" or (case["group"]=="B3" and case["mode"] in ["Interleaved","Churn"]) else case["n"] if case["group"]=="B3" else 1
    assert row["units"]==units
    return row.get("event_ns",row["cpu_time"]*dict(ns=1,us=1000,ms=1e6,s=1e9)[row["time_unit"]]/units)
def failure(group,case,repeat,error):
    manifest["failures"].append(dict(group=group,case=case,repeat=repeat,error=str(error)))
    save()
    log(f"FAILED {group} {case} r{repeat}: {error}")
def speed_round(group,cases,phase="formal"):
    values={c["case"]:[] for c in cases}
    for rep in range(1,args.repetitions+1):
        load_record(f"{group} {phase} {rep}")
        order=list(cases)
        random.Random(42+rep+(1000 if phase!="formal" else 0)).shuffle(order)
        log(f"{group} {phase} {rep}/{args.repetitions}, {len(order)} cases")
        for case in order:
            try: values[case["case"]].append(measure(case,rep,phase))
            except Exception as e: failure(group,case["case"],rep,e)
    return values
def retest(group,cases,values):
    by={x["case"]:x for x in cases}
    med={k:st.median(v) for k,v in values.items() if len(v)==args.repetitions}
    selected={k for k in med if st.stdev(values[k])/st.mean(values[k])>.05}
    for k in med:
        arm=by[k]["arm"]
        if arm=="V2LUT":
            partners=[k.replace("/V2LUT/","/"+a+"/") for a in ["V1Arithmetic","V2Piecewise","V2Bitwise"]]
        elif arm in ["V2Direct","V2PMR"]:
            partners=[k.replace("/V2","/V1")]
            if by[k]["workload"]=="AllClasses":
                partners=[partners[0].rsplit("/",1)[0]+"/64"]
        else:continue
        for other in partners:
            if other in med:
                ratio=med[k]/med[other]
                if abs(ratio-1)<.03 or ratio>1.10:
                    selected.update((k,other))
    todo=[c for c in cases if c["case"] in selected]
    if todo:
        (run/"processed"/(group+"_retest_selection.json")).write_text(json.dumps(sorted(selected),indent=2))
        speed_round(group,todo,"retest")
    manifest.setdefault("retest_cases",{})[group]=len(todo)
def perf_round(cases):
    events=["cycles","instructions","branches","branch-misses","cache-references","cache-misses"]
    def cpus(path):
        s=path.read_text().strip()
        result=set()
        for x in s.split(","):
            b=x.split("-");result.update(range(int(b[0]),int(b[-1])+1))
        return result
    pmu=None
    for name in ["cpu_atom","cpu_core"]:
        path=Path("/sys/bus/event_source/devices")/name/"cpus"
        if path.exists() and args.cpu in cpus(path):pmu=name
    selectors=[f"{pmu}/{e}/u" if pmu else e+":u" for e in events]
    manifest["perf_events"]=selectors
    if not shutil.which("perf"):
        manifest["perf_status"]="perf not installed";return
    probe=command(pin+["perf","stat","-x",";","--no-big-num","-e",",".join(selectors),"--","true"],
                  logfile=logs/"perf-probe.log",required=False)
    if probe:
        manifest["perf_status"]="probe failed; see logs/perf-probe.log";return
    for rep in range(1,args.repetitions+1):
        order=list(cases);random.Random(420+rep).shuffle(order)
        log(f"B1 perf {rep}/{args.repetitions}")
        load_record(f"B1 perf {rep}")
        for c in order:
            prefix=f"r{rep:02d}_"+safe(c["case"])
            try:
                command(pin+["perf","stat","-x",";","--no-big-num","-e",",".join(selectors),"-o",raw/"perf"/(prefix+".stat"),
                             "--",binary("mapping",c["version"]),"--perf",c["arm"],c["mode"],c["workload"],args.perf_passes],
                        output=raw/"perf"/(prefix+".txt"),logfile=logs/"perf.log")
            except Exception as e:failure("B1Perf",c["case"],rep,e)
    manifest["perf_status"]="attempted all B1 cases"
def memory_round():
    for rep in range(1,args.repetitions+1):
        order=[1,2] if rep%2 else [2,1]
        log(f"B2 memory {rep}/{args.repetitions}")
        for v in order:
            try: command(pin+[binary("memory",v)],output=raw/"memory"/f"r{rep:02d}_V{v}.csv",logfile=logs/"memory.log")
            except Exception as e: failure("B2",f"V{v}",rep,e)
def latency_round(cases):
    for rep in range(1,args.repetitions+1):
        order=list(cases);random.Random(142+rep).shuffle(order)
        log(f"B3 latency {rep}/{args.repetitions}")
        load_record(f"B3 latency {rep}")
        for c in order:
            prefix=f"r{rep:02d}_"+safe(c["case"])
            path=tmp/(prefix+".csv")
            try:
                command(pin+[binary("latency",c["version"]),c["arm"],c["mode"],c["workload"],c["n"],args.samples],
                        output=path,logfile=logs/"latency.log")
                with path.open("rb") as f,gzip.open(raw/"latency"/(prefix+".csv.gz"),"wb",compresslevel=5) as out:
                    shutil.copyfileobj(f,out)
                path.unlink()
            except Exception as e:failure("B3Latency",c["case"],rep,e)
def assembly():
    for v in [1,2]:
        command(["objdump","-d","-Mintel","--demangle",binary("mapping",v)],output=run/"assembly"/f"mapping_v{v}.asm")
        # Save compiler-generated assembly from identical Release compile arguments.
        config=json.loads((run/"environment/compile_commands.json").read_text())
        import shlex
        row=next(x for x in config if x["file"].endswith("/mapping.cpp") and f"mapping_v{v}.dir" in x["command"])
        argv=shlex.split(row["command"])
        oi=argv.index("-o");argv[oi+1]=str(run/"assembly"/f"mapping_v{v}.s")
        argv[argv.index("-c")]="-S"
        command(argv)
save()
try:
    snapshot()
    environment()
    build()
    speed,lat=matrix()
    manifest["preflight"]="passed"
    assembly()
    save()
    if not args.smoke:
        for g in ["B1","B2","B3","B4","B5"]:
            manifest["groups"][g]="running";save()
            if g=="B2":memory_round()
            else:
                cases=[c for c in speed if c["group"]==g]
                values=speed_round(g,cases)
                if g=="B1":perf_round(cases)
                if g=="B3":latency_round(lat)
                retest(g,cases,values)
            manifest["groups"][g]="complete" if not any(x["group"].startswith(g) for x in manifest["failures"]) else "partial"
            save()
except Exception as e:
    failure("runner","preflight or orchestration",0,e)
finally:
    manifest["finished"]=dt.datetime.now().astimezone().isoformat()
    save()
    log("Finished "+str(run))
sys.exit(bool(manifest["failures"]))
