"""Replay the same 4096 requests with different unused plan/scratch extents."""
import csv,datetime,hashlib,json,os,random,statistics as st,subprocess,sys
from pathlib import Path

run=Path(sys.argv[1]).resolve()
raw=run/'raw/sensitivity.jsonl'
prior=[json.loads(line) for line in raw.read_text().splitlines()] if raw.exists() else []
done={(d['rep'],d['n'],d['arm'],d['api']) for d in prior}
if '--read-only' not in sys.argv:
    expected=json.loads((run/'measurement.json').read_text())
    for rep in range(5):
        jobs=[(n,v,a) for n in [2048,4095,4096,4097,8192] for v in ['V2','V3'] for a in ['Direct','PMR']]
        random.Random(1042+rep).shuffle(jobs)
        for n,v,a in jobs:
            if (rep,n,v,a) in done:continue
            binary=run/'build/release/suite'/v
            assert hashlib.sha256(binary.read_bytes()).hexdigest()==expected[v]
            cmd=['taskset','-c','20',str(binary),'speed','Interleaved','MixedBypass',str(n),a,'FIFO','100000000']
            env=os.environ.copy()
            atom=run/'environment/atom_type'
            if atom.exists():env['ATOM_TYPE']=atom.read_text().strip()
            result=subprocess.run(cmd,env=env,capture_output=True,text=True,timeout=60)
            entry=dict(rep=rep,n=n,arm=v,api=a,cmd=cmd,exit=result.returncode,
                       out=result.stdout,err=result.stderr,time=datetime.datetime.now().astimezone().isoformat())
            with raw.open('a') as out:print(json.dumps(entry),file=out)
            result.check_returncode()
            prior.append(entry)
groups={}
hashes={}
for x in prior:
    assert x['exit']==0
    p=dict(t.split('=') for t in x['out'].split())
    assert int(p['per_round'])==4096 and hashes.setdefault(x['n'],p['hash'])==p['hash']
    groups.setdefault((x['n'],x['arm'],x['api']),[]).append((float(p['ns'])/int(p['rounds'])/4096,int(p['minor'])/int(p['rounds'])))
assert len(groups)==20 and all(len(rows)==5 for rows in groups.values())
with (run/'processed/sensitivity.csv').open('w') as f:
    writer=csv.writer(f)
    writer.writerow(['plan_n','arm','api','ns_pair','minor_per_epoch','min_ns','max_ns'])
    for k,rows in sorted(groups.items()):
        times,faults=zip(*rows)
        writer.writerow([*k,st.median(times),st.median(faults),min(times),max(times)])
