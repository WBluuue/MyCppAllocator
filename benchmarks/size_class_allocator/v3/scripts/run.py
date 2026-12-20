"""Rebuild, validate, interleave independent processes, then retest selected contrasts."""
import argparse,collections,csv,datetime,gzip,random,statistics as st,sys,traceback,array,math
from setup import *
from matrix import *

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--prepared',type=Path,help='existing preflight directory with all builds')
p.add_argument('--smoke',action='store_true')
p.add_argument('--resume',type=Path,help='reuse only completed records and unchanged measurement sources')
p.add_argument('--finish',action='store_true',help='also summarize, plot and package')
args=p.parse_args()
r=(args.resume or args.prepared or root/'build/benchmarks/v3/results'/datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S_%fZ')).resolve()
print('RUN',r,flush=True)
if not args.resume and not args.prepared:r.mkdir(parents=True)
init(r)
pin=['taskset','-c','20']
suite=r/'build/release/suite'
raw=r/'raw'
cases=matrix()
speed=[c for c in cases if c.mode!='Memory']
timed=[c for c in cases if lat(c)]+[timer]
memory=[c for c in cases if trace(c)]
count=100000
goal=100000000
def stamp():return datetime.datetime.now().astimezone().isoformat()
def append(path,data):
    with path.open('a') as f:f.write(json.dumps(data,separators=(',',':'))+'\n')
def read(path):
    if not path.exists():return []
    with path.open() as f:return [json.loads(s) for s in f]
def say(s):
    status=stamp()+' '+s
    print(status,flush=True)
    with (r/'logs/run.log').open('a') as f:f.write(status+'\n')
def materialize():
    plan=[]
    for kind,rows in [('speed',speed),('latency',timed),('trace',memory)]:
        for c in rows:
            for v in c.versions.split():
                unit='node' if c.api=='Visit' else 'pair'
                if kind=='trace':unit='snapshot'
                if kind=='latency' and c.mode in ('Cold','Warm'):unit='allocate+deallocate (separate)'
                if c==timer:unit='clock'
                plan.append(dict(kind=kind,id=label(c),version=v,unit=unit,reps=1 if kind=='trace' and c.mode!='Memory' else 5,**c._asdict()))
    assert len({(x['kind'],x['id'],x['version']) for x in plan})==len(plan)
    with (r/'matrix.csv').open('w') as f:
        w=csv.DictWriter(f,fieldnames=plan[0]);w.writeheader();w.writerows(plan)
    return plan

def parse(data):
    def val(x):
        try:return int(x)
        except ValueError:
            try:return float(x)
            except ValueError:return x
    return [{k:val(v) for k,v in (part.split('=',1) for part in line.split())} for line in data.splitlines()]
def command(c,v,kind,arg,config='release'):
    return [*pin,str(r/'build'/config/'suite'/v),kind,c.mode,c.work,str(c.n),c.api,c.order,str(arg)]
def execute(c,v,kind,arg,name,config='release'):
    cmd=command(c,v,kind,arg,config)
    tmp=r/'tmp/samples'
    child=dict(os.environ,SAMPLES=str(tmp))
    if kind=='speed' and arg and (r/'environment/atom_type').exists():
        child['ATOM_TYPE']=(r/'environment/atom_type').read_text().strip()
    if kind=='latency':tmp.unlink(missing_ok=True)
    ts=stamp()
    proc=sp.run(cmd,capture_output=True,text=True,env=child,timeout=240)
    append(r/'logs/commands.jsonl',dict(name=name,cmd=cmd,exit=proc.returncode,at=ts,pmu=child.get('ATOM_TYPE'),stderr=proc.stderr))
    if proc.returncode:raise RuntimeError(str(cmd)+'\n'+proc.stderr[-1000:])
    result=parse(proc.stdout)
    assert result
    if kind=='latency':
        data=tmp.read_bytes()
        assert len(data)==result[0]['samples']*8
        if arg==count:
            path=raw/(name+'.u64le.gz')
            with gzip.open(path,'wb',compresslevel=2) as f:f.write(data)
            result[0]['file']=path.name
            result[0]['p99']=sorted(array.array('Q',data))[math.ceil(.99*len(data)/8)-1]
    return result

def precheck():
    for v in ['V3','Unchecked','Head']:
        for sym in ['mycppallocator::detail::PagePool::allocate()','mycppallocator::SizeClassAllocator::allocate(unsigned long, unsigned long)']:
            logcmd(r,['objdump','-dC','-Mintel','--disassemble='+sym,suite/v],'assembly/'+v+'-'+sym.split('::')[-2]+'.s')
    traces=[sp.check_output(pin+[suite/v,'traces']) for v in arms]
    assert len(set(traces))==1
    with gzip.open(raw/'requests.csv.gz','wb') as f:f.write(traces[0])
    hist=root/'build/benchmarks/v2/results/20261218T123047_272811Z/raw/request_traces.csv.gz'
    if hist.exists():
        with gzip.open(hist,'rt') as f:
            lines=[]
            for kind,w,n,i,b,a,value in list(csv.reader(f))[1:]:
                if kind=='MemoryPrefix':lines.append(f'{w},{b},{a}')
                if kind=='ChurnSlot':lines.append(f'slot,{n},{value}')
        assert traces[0].decode().splitlines()[:len(lines)]==lines
        say(f'V2 trace matches {len(lines)} requests and positions')
    for cfg in ['debug','sanitized']:
        for v in arms:
            for c in (Case('B3','Memory','MixedBypass',256,'Direct','Half',''),
                      Case('B1','Churn','MixedAlignment',1024,'PMR','FIFO',''),
                      Case('B2','Fragmented','Node64',1024,'Visit','Random',''),
                      Case('B2','Churned','Unordered',1024,'Visit','Natural',''),
                      Case('B1','Cold','MixedAlignment',256,'Direct','FIFO','')):
                for kind in ['trace']+(['speed'] if c.mode!='Memory' else []):
                    execute(c,v,kind,0,'verify-'+cfg,cfg)
            execute(timed[0],v,'latency',256,'sample-'+cfg,cfg)
        say(cfg+' short traces passed')
    refs={}
    for i,x in enumerate(plan):
        c=Case(*(x[k] for k in Case._fields))
        rows=execute(c,x['version'],x['kind'],256 if x['kind']=='latency' else 0,'smoke')
        if x['kind']=='speed':
            assert rows[0]['rounds']==1 and rows[0]['ns']>0
        for key in ['hash','checksum']:
            for item in rows:
                if key in item:
                    assert refs.setdefault((x['id'],key),item[key])==item[key],x
        if x['kind']=='trace' and c.mode=='Memory':
            assert [d['stage'] for d in rows]==['initial','partial','refill','churn','drained','release']
            fingerprint=[(d['requested'],d['blocks'],d['bypass'],d['live']) for d in rows]
            assert refs.setdefault((x['id'],'memory'),fingerprint)==fingerprint
        append(r/'logs/smoke.jsonl',dict(id=x['id'],kind=x['kind'],version=x['version'],result=rows[-1]))
    say(f'Smoke passed {len(plan)} cases')
    (r/'validated.json').write_text(json.dumps({str(k):v for k,v in refs.items()}))
    return refs

def datafile(kind,phase):return raw/(kind+'-'+phase+'.jsonl')
def runset(rows,kind,phase,nrep):
    path=datafile(kind,phase)
    done={(x['id'],x['v'],x['rep']) for x in read(path)}
    for rep in range(nrep):
        rng=random.Random(42+rep+{'formal':0,'auto':100,'target':200}[phase])
        todo=list(rows);rng.shuffle(todo)
        say(f'{kind} {phase} round {rep+1}/{nrep} comparisons={len(todo)} load={os.getloadavg()[0]}')
        for c in todo:
            vs=c.versions.split()
            offset=(rep+sum(label(c).encode()))%len(vs)
            for v in vs[offset:]+vs[:offset]:
                if (label(c),v,rep) in done:continue
                name=f'{kind}-{phase}-{label(c)}-{v}-{rep}'
                arg={'latency':count,'speed':goal,'trace':0}[kind]
                try:
                    results=execute(c,v,kind,arg,name)
                    for x in results:
                        for key in ['hash','checksum']:
                            if key in x:assert refs[str((label(c),key))]==x[key],name
                    append(path,dict(id=label(c),v=v,rep=rep,at=stamp(),rows=results))
                except Exception:
                    append(r/'logs/failures.jsonl',dict(name=name,error=traceback.format_exc()))
                    say('FAILED '+name)
    return read(path)

def select(measured):
    by=collections.defaultdict(list)
    for x in measured:
        d=x['rows'][0];by[x['id'],x['v']].append(d['ns']/d['rounds']/d['per_round'])
    reasons=collections.defaultdict(list)
    med={}
    for c in speed:
        k=label(c)
        vs=c.versions.split()
        if any(len(by[k,v])!=5 for v in vs):continue
        for v in vs:
            xs=by[k,v];med[k,v]=st.median(xs)
            if st.stdev(xs)/st.mean(xs)>.05:reasons[k].append(v+' CV>5%')
        for i,v in enumerate(vs):
            for ref in vs[:i]:
                ratio=med[k,ref]/med[k,v]
                if abs(ratio-1)<.03:reasons[k].append(v+' near '+ref)
                if ratio<1/1.1:reasons[k].append(v+' regression vs '+ref)
    targeted=set()
    for c in speed:
        if c.mode in ['Cold','Stable','Flip'] or (c.study=='B1' and c.work=='MixedBypass'):
            targeted.add(c)
        if c.study=='B2' and c.n>=655360 and c.mode=='Fragmented':targeted.add(c)
        if c.study=='B5b' and c.mode=='Fragmented':targeted.add(c)
    for c in speed:
        if c.mode!='Warm':continue
        other=c._replace(mode='Cold')
        if other not in speed:continue
        for v in c.versions.split()[1:]:
            ref=c.versions.split()[0]
            if all((label(k),x) in med for k in (other,c) for x in (v,ref)):
                if (med[label(c),ref]-med[label(c),v])*(med[label(other),ref]-med[label(other),v])<0:
                    targeted.add(c)
    (r/'selection.json').write_text(json.dumps(dict(auto=reasons,target=[label(c) for c in speed if c in targeted]),indent=2))
    return [c for c in speed if label(c) in reasons],[c for c in speed if c in targeted]

def perf_diagnostics():
    if not shutil.which('perf') or not (r/'environment/atom_type').exists():return
    for c in speed:
        if not ((c.study=='B1' and c.mode=='Flip' and c.api=='Direct') or
                (c.study=='B2' and c.mode=='Fragmented' and c.n==81920 and c.order=='Creation') or
                (c.study=='B5a' and c.mode=='Warm' and c.work=='Fixed64A8')):continue
        for v in c.versions.split():
            events='cycles instructions branches branch-misses' if c.api!='Visit' else 'mem_load_uops_retired.l1_miss mem_load_uops_retired_misc.l3_miss dtlb_load_misses.walk_completed LLC-load-misses'
            cmd=pin+['perf','stat','-x',',','-e',','.join('cpu_atom/'+e+'/u' for e in events.split()),'--']+command(c,v,'speed',goal)[3:]
            logcmd(r,cmd,'raw/process-perf-'+label(c)+'-'+v+'.txt',False)

if not args.resume and not args.prepared:
    snapshot(r);env(r);build(r)
if not (r/'logs/release-Head-validate.log').is_file():raise RuntimeError('Missing build')
plan=materialize()
files=[*src.glob('*.hpp'),*src.glob('*.cpp'),src/'CMakeLists.txt',src/'scripts/matrix.py']
state={f.name:sha(f) for f in files}
state.update({v:sha(suite/v) for v in arms})
stampfile=r/'measurement.json'
if args.resume:
    if json.loads(stampfile.read_text())!=state:raise RuntimeError('Inputs changed')
else:stampfile.write_text(json.dumps(state,indent=2))
if not args.resume or not (r/'validated.json').exists():
    precheck()
refs=json.loads((r/'validated.json').read_text())
if args.smoke:sys.exit(0)
runset([c for c in memory if c.mode=='Memory'],'trace','formal',5)
runset([c for c in memory if c.mode!='Memory'],'trace','formal',1)
formal=runset(speed,'speed','formal',5)
runset(timed,'latency','formal',5)
auto,target=select(formal)
runset(auto,'speed','auto',5)
runset(target,'speed','target',5)
runset(timed,'latency','target',5)
perf_diagnostics()
say('Measurement complete')
if args.finish:sp.run(['bash',src/'scripts/finish.sh',r],check=True)
