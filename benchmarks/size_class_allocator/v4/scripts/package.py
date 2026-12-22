"""Archive exact measured inputs and complete records; publish selected summaries."""
from setup import *
import argparse,csv,gzip,re,zipfile

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('run',type=Path)
p.add_argument('--publish',action='store_true')
args=p.parse_args()
r=args.run.resolve()
out=r/'processed'
def read(p):return json.loads(p.read_text())
def readrows(p):
    with p.open() as f:
        for line in f:yield json.loads(line)
def require(value,message):
    if not value:raise RuntimeError(str(message))
results=read(out/'inventory.json')
require(not results['missing'] and not results['failures'],results)
versions=read(r/'source/versions.json')
identity=read(r/'measurement.json')
for v in arms:
    tree=inventory(r/'source'/v/'include')
    require(hashlib.sha256(json.dumps(tree,sort_keys=True).encode()).hexdigest()==versions['include_sha256'][v],v)
    binary=r/'build/release/suite'/v
    if binary.exists():require(sha(binary)==identity[v],binary)
require(inventory(r/'source/shared')==versions['shared_files'],'shared inputs')
for name,value in identity.items():
    if name not in arms:require(sha(src/('scripts' if name.endswith('.py') else '')/name)==value,name)
for cfg in ('debug','release','sanitized'):
    for v,count in [('V3',113),('E1',117)]:
        require(f'100% tests passed out of {count}' in (r/'logs'/f'{cfg}-{v}-tests.log').read_text(),(cfg,v))
    for v in arms:
        require('stage=validated_all_classes' in (r/'logs'/f'{cfg}-{v}-validate.log').read_text(),(cfg,v))
with (r/'matrix.csv').open() as f:
    matrix={(x['id'],x['kind'],x['arm']) for x in csv.DictReader(f)}
smoke={(x['id'],x['kind'],x['arm']) for x in readrows(r/'logs/smoke.jsonl')}
require(matrix==smoke and len(matrix)==results['matrix_entries'],'smoke coverage')
for phase in ('formal','retest'):
    for x in readrows(r/'raw'/f'latency-{phase}.jsonl'):
        row=x['rows'][0]
        with gzip.open(r/'raw'/row['file'],'rb') as f:
            require(len(f.read())==row['samples']*8,row['file'])
# Published data is compact. Full per-process records and raw samples remain in the archive.
published=r/'data'
published.mkdir(exist_ok=True)
for name in ('speed','comparison','memory','activity','latency','pmu'):
    shutil.copyfile(out/(name+'.csv'),published/(name+'.csv'))
for path,name in [(r/'matrix.csv','matrix.csv'),(r/'selection.json','selection.json'),
                  (out/'inventory.json','inventory.json'),(r/'source/versions.json','versions.json'),
                  (r/'measurement.json','measurement.json')]:
    data=path.read_bytes().replace(b'\r\n',b'\n')
    (published/name).write_bytes(data)
env=[]
for name in ('cpu.txt','cpu20.txt','kernel.txt','os.txt','memory.txt','compiler.txt','glibc.txt','cmake.txt','ninja.txt','perf.txt','benchmark.pc','details.json','release-flags.json','plot.txt'):
    path=r/'environment'/name
    if path.exists():env.append('['+name+']\n'+path.read_text().rstrip())
(published/'environment.txt').write_text('\n'.join(line.rstrip() for line in '\n\n'.join(env).splitlines())+'\n')
figures=sorted((r/'figures').glob('*.png'))
require(len(figures)==12 and all(f.read_bytes()[:8]==b'\x89PNG\r\n\x1a\n' for f in figures),'figure set')
docs=[r/'README.md',r/'README.zh-CN.md']
def rows(doc):return [s for s in doc.read_text().splitlines() if s.startswith('|')]
require(rows(docs[0])==rows(docs[1]),'bilingual numerical tables')
for doc in docs:
    for link in re.findall(r'\]\(([^)]+)\)',doc.read_text()):
        if '://' not in link:require((r/link).is_file(),(doc,link))
if args.publish:
    for f in [*published.iterdir(),*figures,*docs]:
        rel=f.relative_to(r)
        target=src/rel
        target.parent.mkdir(exist_ok=True)
        if target.exists():
            require(target.read_bytes()==f.read_bytes(),f'refusing to overwrite {target}')
        else:shutil.copyfile(f,target)
files={}
for folder in ('raw','processed','source','figures','environment','logs','data'):
    for f in sorted((r/folder).rglob('*')):
        if f.is_file():
            require(not f.is_symlink() and '__pycache__' not in f.parts and f.suffix not in ('.o','.a','.so','.exe','.pyc','.zip'),f)
            with f.open('rb') as handle:require(handle.read(4)!=b'\x7fELF',f)
            files[f.relative_to(r).as_posix()]=f
for name in ('README.md','README.zh-CN.md','matrix.csv','selection.json','measurement.json','validated.json'):
    files[name]=r/name
prefix='benchmarks/size_class_allocator/v4/'
for glob in ('*.hpp','*.cpp','CMakeLists.txt','scripts/*.py','scripts/*.sh'):
    for f in sorted(src.glob(glob)):
        files[prefix+f.relative_to(src).as_posix()]=f
status=dict(run=r.name,complete=True,inventory=results,source_versions=versions,
            note='Formal and independent retest records are separate. E1 is V4; all measured snapshots and variant diffs are included.')
if (root/'.git').exists():
    status['packaging_git_status']=git('status','--short','--branch').decode()
(r/'status.json').write_text(json.dumps(status,indent=2)+'\n')
files['status.json']=r/'status.json'
manifest={name:dict(bytes=f.stat().st_size,sha256=sha(f)) for name,f in sorted(files.items())}
(r/'manifest.json').write_text(json.dumps(dict(algorithm='SHA256',files=manifest),indent=2)+'\n')
files['manifest.json']=r/'manifest.json'
dest=root/'build/benchmarks/v4'
dest.mkdir(parents=True,exist_ok=True)
zip_path=dest/'MyCppAllocator_V4_Benchmark.zip'
i=0
while zip_path.exists():
    i+=1
    zip_path=dest/f'MyCppAllocator_V4_Benchmark_{r.name}_{i}.zip'
top='MyCppAllocator_V4_Benchmark/'
with zipfile.ZipFile(zip_path,'x',zipfile.ZIP_DEFLATED,compresslevel=6) as z:
    for name,f in sorted(files.items()):z.write(f,top+name)
with zipfile.ZipFile(zip_path) as z:
    require(z.testzip() is None,'CRC')
    require(set(z.namelist())=={top+name for name in files},'file list')
    for name,rec in manifest.items():
        b=z.read(top+name)
        require(len(b)==rec['bytes'] and hashlib.sha256(b).hexdigest()==rec['sha256'],name)
digest=sha(zip_path)
zip_path.with_suffix('.zip.sha256').write_text(digest+'  '+zip_path.name+'\n')
if args.publish:
    (src/'data/archive.sha256').write_text(digest+'  '+zip_path.name+'\n')
print(zip_path,zip_path.stat().st_size,'bytes',len(files),'files, CRC + SHA256 OK',digest)
