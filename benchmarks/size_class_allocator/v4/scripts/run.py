"""Run all cases in independent balanced processes and keep formal/retest records separate."""
from setup import *
from matrix import *
import argparse, collections, csv, datetime, gzip, math, random, statistics, traceback

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--prepared',type=Path)
p.add_argument('--resume',type=Path)
p.add_argument('--smoke',action='store_true')
p.add_argument('--finish',action='store_true')
args=p.parse_args()
r=(args.resume or args.prepared or root/'build/benchmarks/v4/results'/datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S_%fZ')).resolve()
if not args.resume and not args.prepared:r.mkdir(parents=True)
init(r)
print('RUN',r,flush=True)
def stamp():return datetime.datetime.now().astimezone().isoformat()
def say(message):
    line=stamp()+' '+str(message)
    print(line,flush=True)
    with (r/'logs/run.log').open('a') as f:print(line,file=f)
def append(file,obj):
    with file.open('a') as f:print(json.dumps(obj,separators=(',',':')),file=f)
def read(file):
    if file.exists():
        with file.open() as f:return [json.loads(x) for x in f]
    return []
def parse(text):
    def value(v):
        try:return int(v)
        except ValueError:
            try:return float(v)
            except ValueError:return v
    return [{k:value(v) for k,v in (part.split('=',1) for part in line.split())} for line in text.splitlines() if line.strip()]
def execute(c,v,kind,arg,name,cfg='release',save_samples=False):
    cmd=['taskset','-c','20',str(r/'build'/cfg/'suite'/v),kind,c.mode,c.work,str(c.n),c.api,c.order,str(arg)]
    tmp=r/'tmp/samples.bin'
    env=dict(os.environ,SAMPLES=str(tmp))
    if kind=='pmu' and (r/'environment/atom_type').exists():env['ATOM_TYPE']=(r/'environment/atom_type').read_text().strip()
    result=sp.run(cmd,capture_output=True,text=True,env=env,timeout=180)
    append(r/'logs/commands.jsonl',dict(name=name,cmd=cmd,exit=result.returncode,stderr=result.stderr,time=stamp(),atom=env.get('ATOM_TYPE')))
    if result.returncode:raise RuntimeError(name+' '+result.stderr[-2000:])
    rows=parse(result.stdout)
    assert rows,name
    if kind=='latency':
        samples=tmp.read_bytes()
        assert len(samples)==rows[0]['samples']*8
        if save_samples:
            file=r/'raw'/(name+'.u64le.gz')
            with gzip.open(file,'wb',compresslevel=2) as f:f.write(samples)
            rows[0]['file']=file.name
    return rows

def check_trace(c,v,rows):
    if c==timer:return
    if c.mode in ('Reclaim','Replace','UpstreamFree','Growth','Reuse','Access'):
        before=next(x for x in rows if x.get('stage')=='before_replacement')
        assert before['pages']==2 and before['empty']==1 and before['partial']==1,(c,v,before)
        after=next(x for x in rows if x.get('stage')=='after')
        assert after['reclaimed']==(0 if v=='V3' else 1),(c,v,after)
        assert after['page_allocs']==(3 if c.mode=='Growth' and v!='V3' else 2),(c,v,after)
    assert next(x for x in rows if x.get('stage')=='release')['current']==0

def fingerprint(rows):
    return [[x['stage'],x['live'],x['requested'],x['blocks'],x['bypass_requested'],x['allocs'],x['returns']]
            for x in rows if 'stage' in x]

def validate_plan():
    refs={}
    for cfg in ('debug','sanitized'):
        for v in arms:
            for c in [Case('Check','Churn','MixedAlignment',256,'Direct','FIFO',v),
                      Case('Check','Memory','MixedAlignment',1024,'Direct','LongLived',v),
                      Case('Check','Repeated','Fixed64A8',127,'Direct','FIFO',v)]:
                execute(c,v,'trace',0,'validation-'+cfg,cfg)
                if c.mode!='Memory':execute(c,v,'speed',1,'validation-'+cfg,cfg)
        for v in ('E1','KeepNew'):
            c=Case('Check','Reuse','Fixed320A8',50,'Direct','Between',v)
            check_trace(c,v,execute(c,v,'trace',0,'validation-'+cfg,cfg))
        say(cfg+' short trajectories passed')
    for x in plan():
        c=Case(*(x[k] for k in Case._fields))
        kind,v=x['kind'],x['arm']
        rows=execute(c,v,kind,argument(c,kind,True),'smoke')
        if c!=timer:
            h=next(t['hash'] for t in rows if 'hash' in t)
            assert refs.setdefault(x['id'],h)==h,x
        if kind=='trace':
            check_trace(c,v,rows)
            fp=fingerprint(rows)
            assert refs.setdefault(x['id']+'-trace',fp)==fp,(x,'logical trace')
        append(r/'logs/smoke.jsonl',dict(id=x['id'],kind=kind,arm=v,result=rows[-1]))
    (r/'validated.json').write_text(json.dumps(refs,indent=2))
    say('Smoke passed '+str(len(plan()))+' entries')

def runset(cases,kind,phase):
    file=r/'raw'/f'{kind}-{phase}.jsonl'
    completed={(d['id'],d['arm'],d['rep']) for d in read(file)}
    for rep in range(max(reps(c,kind) for c in cases)):
        order=list(cases)
        random.Random(42+rep+{'formal':0,'retest':1000}[phase]).shuffle(order)
        say(f'{kind} {phase} round {rep+1}: {len(order)} matched sets')
        for c in order:
            if rep>=reps(c,kind):continue
            versions=c.arms.split()
            offset=(rep+sum(label(c).encode()))%len(versions)
            for v in versions[offset:]+versions[:offset]:
                if (label(c),v,rep) in completed:continue
                name=f'{kind}-{phase}-{label(c)}-{v}-{rep}'
                try:
                    rows=execute(c,v,kind,argument(c,kind),name,save_samples=kind=='latency')
                    if c!=timer:
                        h=next(t['hash'] for t in rows if 'hash' in t)
                        assert refs[label(c)]==h,name
                    if kind=='trace':
                        check_trace(c,v,rows)
                        assert refs[label(c)+'-trace']==fingerprint(rows),name
                    append(file,dict(id=label(c),arm=v,rep=rep,time=stamp(),rows=rows))
                except Exception:
                    append(r/'logs/failures.jsonl',dict(name=name,error=traceback.format_exc()))
                    raise
    return read(file)

def select(formal):
    by=collections.defaultdict(list)
    for x in formal:
        d=x['rows'][0]
        by[x['id'],x['arm']].append(d['ns']/(d['rounds']*d['per_round']))
    reasons={}
    for c in matrix():
        if 'speed' not in kinds(c):continue
        k=label(c);vs=c.arms.split()
        values=[by[k,v] for v in vs]
        med=[statistics.median(a) for a in values]
        why=[]
        if any(statistics.stdev(a)/statistics.mean(a)>.05 for a in values):why.append('CV>5%')
        if max(med)/min(med)>2:why.append('extreme median ratio >2')
        if any(min(a)<max(b) and max(a)>min(b) for i,a in enumerate(values) for b in values[i+1:]):why.append('overlapping ranges / rank uncertainty')
        if c.group=='B4' or c.group=='B1' and (is_event(c) or c.mode=='Cold' and c.work=='MixedAlignment'):
            why.append('targeted replacement/phase/cold check')
        if why:reasons[k]=why
    (r/'selection.json').write_text(json.dumps(reasons,indent=2))
    return [c for c in matrix() if label(c) in reasons]

if not args.resume and not args.prepared:
    snapshot(r);environment(r);build(r)
files=[*src.glob('*.hpp'),*src.glob('*.cpp'),src/'CMakeLists.txt',src/'scripts/matrix.py']
identity={f.name:sha(f) for f in files}
identity.update({v:sha(r/'build/release/suite'/v) for v in arms})
if args.resume:assert json.loads((r/'measurement.json').read_text())==identity,'changed binaries/harness'
else:(r/'measurement.json').write_text(json.dumps(identity,indent=2))
rows=plan()
with (r/'matrix.csv').open('w',newline='') as f:
    w=csv.DictWriter(f,fieldnames=rows[0]);w.writeheader();w.writerows(rows)
if not args.resume or not (r/'validated.json').exists():validate_plan()
refs=json.loads((r/'validated.json').read_text())
if args.smoke:raise SystemExit(0)
for kind in ('trace','speed','pmu','latency'):
    subset=[c for c in matrix() if kind in kinds(c)]
    if kind=='latency':subset.append(timer)
    results=runset(subset,kind,'formal')
    if kind=='speed':formal=results
chosen=select(formal)
runset(chosen,'speed','retest')
lat_retest=[c for c in matrix() if 'latency' in kinds(c) and (c in chosen or c.group=='B4')]
runset(lat_retest+[timer],'latency','retest')
say('Measurement complete')
if args.finish:
    sp.run(['bash',src/'scripts/finish.sh',r],check=True)
