"""One fresh run directory per invocation. All experiment processes are serial."""
import argparse,csv,datetime as dt,hashlib,json,os,pathlib,shutil,subprocess as sp,sys,time,traceback,gzip
P=pathlib.Path
B=P('build/benchmarks/v1').resolve()
scripts=P(__file__).resolve().parent
names='allocation_bench unpooled_bench growth_bench pool_metadata_bench chunk_policy_bench pmr_container_bench memory_efficiency latency_bench'.split()
groups={f'B{i}':name for i,name in enumerate(names,1)}
def parse():
    p=argparse.ArgumentParser()
    mode=p.add_mutually_exclusive_group(required=True)
    mode.add_argument('--smoke',action='store_true')
    mode.add_argument('--full',action='store_true')
    mode.add_argument('--group',choices=groups)
    p.add_argument('--cpu',type=int,default=2)
    p.add_argument('--repetitions',type=int,default=5)
    p.add_argument('--min-time',type=float,default=.1)
    p.add_argument('--measure-only',action='store_true')
    return p.parse_args()
args=parse()
if os.geteuid()==0 or args.cpu not in os.sched_getaffinity(0):
    sys.exit('Need an unprivileged process with requested CPU in affinity mask')
if args.min_time<.1 or args.repetitions<5:sys.exit('Formal minimum is five repetitions at 0.1s')
runid=dt.datetime.now(dt.timezone.utc).strftime('%Y%m%dT%H%M%S_%fZ')
r=B/'results'/runid
r.mkdir(parents=True)
print('Run:',r,flush=True)
for path in ['raw','processed','environment','logs','source_snapshot','figures','reproduction']:
    (r/path).mkdir()
logs=r/'logs'
env=r/'environment'
raw=r/'raw'
snap=r/'source_snapshot'
pin=['taskset','-c',str(args.cpu)]
manifest=dict(run_id=runid,cpu=args.cpu,seed=42,settings=vars(args),started=dt.datetime.now().astimezone().isoformat(),
              groups={g:'not run' for g in groups},failures=[],source='source_snapshot',status='preflight')
def save():
    (r/'manifest.json').write_text(json.dumps(manifest,indent=2))
def log(line):
    msg=dt.datetime.now().astimezone().isoformat()+' '+line
    print(msg,flush=True)
    with (logs/'benchmark_run.log').open('a') as f:print(msg,file=f)
def cmd(argv,file='control.log',out=None,environ=None):
    log(' '.join(map(str,argv)))
    with (logs/file).open('ab') as f:
        with (out.open('wb') if out else open(os.devnull,'wb')) as dest:
            result=sp.run(argv,stdout=dest if out else f,stderr=f,env=environ)
    log(f'exit={result.returncode}')
    result.check_returncode()
def capture(argv):
    return sp.run(argv,text=True,stdout=sp.PIPE,stderr=sp.STDOUT).stdout
def record(file,command):
    (env/file).write_text(capture(['bash','-c',command]))
def verify_json(path,expected,reps):
    doc=json.loads(path.read_text())
    counts={}
    for row in doc['benchmarks']:
        if row.get('error_occurred') or row.get('skipped'):raise ValueError(row)
        if row.get('run_type')!='iteration':continue
        key=row['run_name']
        g,a,m,w,n=key.split('/')
        units=4096 if m in ['Interleaved','Churn'] and g!='B6' else int(n) if m in ['Cold','Batch'] else 1
        assert row['units']==units and row['iterations']>0,(key,row)
        counts[key]=counts.get(key,0)+1
    if counts!={x:reps for x in expected}:raise ValueError((path,len(counts),len(expected)))
def describe(key):
    g,a,m,w,n=key.split('/')
    scope='CPU and wall, timed loop'
    unit='pair'
    if g=='B6':unit='container workload'
    elif g=='B3' or (g=='B2' and m!='Pair') or (g=='B4' and w=='Classes' and m!='Lifecycle'):
        scope='steady_clock event_ns excluding preparation; CPU/real cover harness'
        unit='deallocate' if w.startswith('Lookup') else ('allocate' if g=='B3' else m.lower())
    elif m=='Lifecycle':unit='construct + destroy'
    return [g,key,a,m,w,n,scope,unit]
def snapshot():
    for d in ['include','tests','benchmarks']:
        for path in P(d).rglob('*'):
            if not path.is_file() or path.suffix not in ('.cpp','.hpp','.py','.md','.sh','.txt'):continue
            dst=snap/path
            dst.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(path,dst)
    shutil.copyfile('CMakeLists.txt',snap/'CMakeLists.txt')
    for key,argv in [('head',['rev-parse','HEAD']),('branch',['branch','--show-current']),('status',['status','--short','-uall']),('diff',['diff']),('cached',['diff','--cached'])]:
        value=capture(['git',*argv]) if P('.git').exists() else 'no git checkout'
        (env/(key+'.txt')).write_text(value)
        if key in ['head','branch']:manifest[key]=value.strip()
        if key=='status':manifest['dirty']=bool(value)
    with (env/'source.sha256').open('w') as f:
        for path in sorted(snap.rglob('*')):
            if path.is_file():print(hashlib.sha256(path.read_bytes()).hexdigest(),path.relative_to(snap),file=f)
def preflight():
    snapshot()
    cmd(['cmake','-S','benchmarks','-B',B,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_CXX_COMPILER=g++'],'configure.log')
    cmd(['cmake','--build',B,'--clean-first','--parallel','2'],'build.log')
    shutil.copyfile(B/'compile_commands.json',env/'compile_commands.json')
    c=B/'correctness'
    cmd(['cmake','-S','.','-B',c,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DBUILD_TESTING=ON','-DCMAKE_CXX_FLAGS=-Wall -Wextra -Wpedantic'],'correctness.log')
    cmd(['cmake','--build',c,'--parallel','2'],'correctness.log')
    cmd(['ctest','--test-dir',c,'--output-on-failure','--no-tests=error'],'correctness.log')
    cmd(pin+[B/'bin/validate',raw],'validation.log')
    matrix=[]
    for g,app in groups.items():
        if g in ['B7','B8']:continue
        listing=capture(pin+[B/'bin'/app,'--benchmark_list_tests']).splitlines()
        assert len(listing)==len(set(listing))==[105,96,16,42,72,96][int(g[1])-1],listing[:3]
        cases[g]=listing
        matrix.extend(map(describe,listing))
        path=logs/(g+'_smoke.json')
        cmd(pin+[B/'bin'/app,'--benchmark_dry_run','--benchmark_out='+str(path),'--benchmark_out_format=json'],'smoke_test.log')
        verify_json(path,listing,1)
    for g in ['B7','B8']:
        path=logs/(g+'_smoke.csv')
        cmd(pin+[B/'bin'/groups[g],'smoke'],'smoke_test.log',path)
        with path.open() as f:
            if g=='B7':
                for x in csv.DictReader(f):
                    if x['phase']=='empty':
                        a,m,w,n=[x[k] for k in ('allocator','mode','workload','n')]
                        matrix.append([g,f'{g}/{a}/{m}/{w}/{n}',a,m,w,n,'upstream snapshots','bytes'])
                    if x['phase']=='released':assert int(x['outstanding'])==0
            else:
                for x in csv.DictReader(f):
                    if x['sample']=='0':
                        a,w,m=[x[k] for k in ('allocator','path','operation')]
                        n=10000 if w.startswith('Growth') else 100000
                        matrix.append([g,f'{g}/{a}/{m}/{w}',a,m,w,n,'single steady_clock interval','ns'])
    assert len(matrix)==427+193+34,len(matrix)
    with (r/'experiment_matrix.csv').open('w') as f:
        csv.writer(f).writerows([['group','benchmark_name','allocator','mode','workload','n','timing_scope','unit'],*matrix])
    manifest['matrix']={g:sum(x[0]==g for x in matrix) for g in groups}
    record('system.txt','date -Is; uname -srvm; cat /etc/os-release; uptime; free -b; cat /proc/loadavg')
    record('cpu.txt',f'lscpu; lscpu -e; lscpu -C; taskset -pc $$; taskset -c {args.cpu} taskset -pc 0; for f in /sys/devices/system/cpu/cpu{args.cpu}/cpufreq/scaling_governor /sys/devices/system/cpu/cpu{args.cpu}/topology/thread_siblings_list /sys/devices/system/cpu/smt/active /sys/devices/system/cpu/intel_pstate/no_turbo /sys/devices/system/cpu/cpufreq/boost; do echo "$f"; cat "$f"; done')
    record('compiler.txt','g++ --version; cmake --version; ninja --version; python3 --version; ldd build/benchmarks/v1/bin/allocation_bench; grep -E "benchmark_DIR|CMAKE_CXX_FLAGS" build/benchmarks/v1/CMakeCache.txt')
    manifest['status']='smoke passed'
    save()
def measure(g):
    binary=B/'bin'/groups[g]
    record(g+'_load.txt','date -Is; uptime; free -b')
    if g in cases:
        path=raw/(g+'.json')
        cmd(pin+[binary,'--benchmark_repetitions='+str(args.repetitions),'--benchmark_min_time='+str(args.min_time)+'s','--benchmark_report_aggregates_only=false','--benchmark_out_format=json','--benchmark_out='+str(path)],g+'.log')
        verify_json(path,cases[g],args.repetitions)
    elif g=='B7':cmd(pin+[binary],'B7.log',raw/'memory.csv')
    else:
        path=r/'latency.csv'
        cmd(pin+[binary],'B8.log',path)
        with path.open('rb') as f,gzip.open(raw/'latency.csv.gz','wb',compresslevel=5) as dest:shutil.copyfileobj(f,dest)
        path.unlink()
cases={}
save()
try:
    preflight()
    if not args.smoke:
        for g in ([args.group] if args.group else groups):
            manifest['groups'][g]='running';save()
            try:
                measure(g)
                manifest['groups'][g]='complete'
            except Exception as e:
                manifest['failures'].append(str(e));manifest['groups'][g]='failed'
                log(traceback.format_exc())
            save()
        manifest['status']='partial' if manifest['failures'] else 'measured'
except Exception as e:
    manifest['status']='preflight failed';manifest['failures'].append(str(e));log(traceback.format_exc())
manifest['finished']=dt.datetime.now().astimezone().isoformat()
save()
if not args.measure_only and not args.smoke and manifest['status']!='preflight failed':
    cmd(['bash',scripts/'finish.sh',r],'analysis.log')
sys.exit(int(bool(manifest['failures'])))
