"""Package only reproducible inputs, logs and results. Never replace an older ZIP."""
from pathlib import Path
import argparse,csv,gzip,hashlib,json,re,subprocess,zipfile
from setup import root,src,arms,inventory,sha

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('run',type=Path)
parser.add_argument('--publish',action='store_true',help='copy selected new or identical files into this V3 study')
args=parser.parse_args()
r=args.run.resolve()
out=r/'processed'
def digest(data):return hashlib.sha256(data).hexdigest()
def read(path):return json.loads(path.read_text())
def lines(path):
    with path.open() as f:
        for line in f:yield json.loads(line)
def require(condition,what):
    if not condition:raise RuntimeError(str(what))
def report(path,obj):path.write_text(json.dumps(obj,ensure_ascii=False,indent=2)+'\n')

results=read(out/'inventory.json')
require(not results['failures'] and not results['missing'],results)
versions=read(r/'source/versions.json')
identity=read(r/'measurement.json')
for v in arms:
    tree=inventory(r/'source'/v/'include')
    require(digest(json.dumps(tree,sort_keys=True).encode())==versions[v+'_sha256'],v)
    binary=r/'build/release/suite'/v
    if binary.exists():require(sha(binary)==identity[v],binary)
for name,value in identity.items():
    if name in arms:continue
    require(sha(src/('scripts' if name.endswith('.py') else '')/name)==value,name)
for cfg in ['debug','release','sanitized']:
    for v in arms:
        require((r/'logs'/f'{cfg}-{v}-validate.log').read_text().count('block=')>=20,(cfg,v))
    for v in arms[:2]:
        require('100% tests passed' in (r/'logs'/f'{cfg}-{v}-tests.log').read_text(),(cfg,v))
smoke={(d['kind'],d['id'],d['version']) for d in lines(r/'logs/smoke.jsonl')}
with (r/'matrix.csv').open() as f:
    plan={(d['kind'],d['id'],d['version']) for d in csv.DictReader(f)}
require(len(plan)==results['cases'] and plan==smoke,'smoke coverage')
for f in (r/'raw').glob('*-*.jsonl'):
    keys=set()
    for d in lines(f):
        k=(d['id'],d['v'],d['rep'])
        require(k not in keys,(f,k))
        keys.add(k)
        if f.name.startswith('latency'):
            row=d['rows'][0]
            with gzip.open(r/'raw'/row['file'],'rb') as data:
                require(len(data.read())==row['samples']*8,k)
require(sum(x['exit']==0 for x in lines(r/'raw/sensitivity.jsonl'))==100,'sensitivity')
for name in ['speed','speed_processes','memory','locality','latency','latency_processes',
             'snapshots','requests','capacity','activity','comparison','pmu','sensitivity']:
    require((out/(name+'.csv')).stat().st_size>50,name)
images=sorted((r/'figures').glob('*.png'))
require(len(images)==12 and all(x.read_bytes()[:8]==b'\x89PNG\r\n\x1a\n' for x in images),'figures')
require((r/'assembly/V3-PagePool.s').stat().st_size>1000,'assembly')
published={f'data/{k}.csv':out/(k+'.csv') for k in 'speed comparison memory locality activity requests capacity latency sensitivity pmu'.split()}
published.update({'data/matrix.csv':r/'matrix.csv','data/selection.json':r/'selection.json',
                  'data/inventory.json':out/'inventory.json','data/versions.json':r/'source/versions.json'})
published.update({'figures/'+x.name:x for x in images})
if args.publish:
    for rel,p in published.items():
        target=src/rel
        target.parent.mkdir(exist_ok=True)
        data=p.read_bytes()
        if p.suffix=='.csv':data=data.replace(b'\r\n',b'\n')
        if target.exists():
            require(target.read_bytes()==data,f'Refusing to overwrite {target}')
        else:
            with target.open('xb') as f:f.write(data)
files={}
for folder in ['logs','assembly','raw','processed','source','figures','environment']:
    for f in sorted((r/folder).rglob('*')):
        if f.is_file():
            require(not f.is_symlink() and '__pycache__' not in f.parts and f.suffix not in
                    ['.o','.a','.so','.exe','.pyc','.zip'] and f.read_bytes()[:4]!=b'\x7fELF',f)
            files[f.relative_to(r).as_posix()]=f
for f in ['matrix.csv','selection.json','validated.json','measurement.json']:files[f]=r/f
prefix='benchmarks/size_class_allocator/v3/'
for glob in ['*.hpp','*.cpp','CMakeLists.txt','scripts/*.py','scripts/*.sh']:
    for f in sorted(src.glob(glob)):files[prefix+f.relative_to(src).as_posix()]=f
def contents(f):return f if isinstance(f,bytes) else f.read_bytes()
# These files identify the original published run, even when packaging a replay.
published_provenance = ('archive.sha256', 'manifest.json', 'measurement-source.sha256', 'environment.txt')
for name in published_provenance:
    provenance = src/'data'/name
    if not provenance.is_file():
        provenance = root/'data'/name
    if provenance.is_file():
        files['data/'+name] = provenance
reports=[]
for name in ['README.md','README.zh-CN.md']:
    if (src/name).exists():
        text=(src/name).read_text()
        for f in ['matrix.csv','selection.json']:text=text.replace('(data/'+f+')','('+f+')')
        text=text.replace('(data/versions.json)','(source/versions.json)').replace('(data/','(processed/').replace('(scripts/','('+prefix+'scripts/')
        for provenance in published_provenance:
            text=text.replace('(processed/'+provenance+')','(data/'+provenance+')')
    else:text=(root/name).read_text()
    files[name]=text.encode()
    reports.append(text)
for doc in reports:
    for link in re.findall(r'\]\(([^)]+)\)',doc):
        if '://' not in link:require(link in files,link)
    require(len(set(re.findall(r'\]\((figures/[^)]+)\)',doc)))==12,'figure references')
def rows(text):return [s for s in text.splitlines() if s.startswith('|') and re.search(r'\d',s)]
require(rows(reports[0])==rows(reports[1]),'bilingual table drift')
state={'status':'complete','report_reference':'v36 (historical numbers remain fixed on replay)',
       'run':r.name,'versions':versions,'counts':results,'diagnostic_processes':100,
       'process_perf_files':len(list((r/'raw').glob('process-perf*'))),
       'matrix':'matrix.csv','logs':'logs/commands.jsonl','pmu':'processed/pmu.csv'}
if (root/'.git').exists():
    state['packaging_status']=subprocess.check_output(['git','--no-optional-locks','status','--short','--branch','--untracked-files=all'],cwd=root,text=True)
report(r/'status.json',state)
files['status.json']=r/'status.json'
def describe(f):
    b=contents(f)
    return dict(bytes=len(b),sha256=digest(b))
manifest={k:describe(f) for k,f in sorted(files.items())}
report(r/'manifest.json',dict(algorithm='SHA256',files=manifest))
files['manifest.json']=r/'manifest.json'
directory=root/'build/benchmarks/v3'
directory.mkdir(exist_ok=True,parents=True)
target=directory/'MyCppAllocator_V3_Benchmark.zip'
i=0
while target.exists():
    i+=1
    target=directory/f'MyCppAllocator_V3_Benchmark_{r.name}_{i}.zip'
folder='MyCppAllocator_V3_Benchmark/'
with zipfile.ZipFile(target,'x',zipfile.ZIP_DEFLATED,compresslevel=6) as z:
    for rel,f in sorted(files.items()):
        z.writestr(folder+rel,contents(f))
with zipfile.ZipFile(target) as z:
    require(z.testzip() is None,'CRC failure')
    require(sorted(z.namelist())==sorted(folder+k for k in files),'file list')
    for name,record in manifest.items():require(describe(z.read(folder+name))==record,name)
checksum=sha(target)
target.with_suffix('.zip.sha256').write_text(checksum+'  '+target.name+'\n')
print(target, target.stat().st_size,'bytes',len(files),'files, CRC + SHA256 OK', checksum)
