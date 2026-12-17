"""Package a verified run, preserving the exact measurement inputs."""
import csv,hashlib,json,os,shutil,sys,zipfile
from pathlib import Path
r=Path(sys.argv[1]).resolve()
b=Path('build/benchmarks/v1').resolve()
if not r.is_relative_to(b/'results'):raise ValueError('select a run under build/benchmarks/v1/results')
m=json.loads((r/'manifest.json').read_text())
s=r/'source_snapshot'
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
for line in (r/'environment/source.sha256').read_text().splitlines():
    digest,path=line.split(' ',1)
    if sha(s/path)!=digest:raise ValueError('measurement snapshot mismatch '+path)
for path in Path('benchmarks').rglob('*'):
    if path.is_file() and path.suffix in ('.py','.sh','.md'):
        dest=s/path
        if not dest.exists():shutil.copyfile(path,dest)
        elif sha(path)!=sha(dest):
            update=r/'reproduction'/path
            update.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(path,update)
# Keep published baseline figures and tables beside their report, separate from this run.
v1=Path('benchmarks/size_class_allocator/v1')
for folder in ('figures','data'):
    for path in (v1/folder).glob('*'):
        if path.suffix in ('.png','.csv','.txt','.sha256') and not (s/path).exists():
            (s/path).parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(path,s/path)
(r/'README.md').write_text(
    '# MyCppAllocator V1\n\n[Run results](REPORT.md) · [Matrix](experiment_matrix.csv) · '
    '[Reproduction](reproduction/commands.md)\n\n'
    'Run commands from source_snapshot/. The reports under source_snapshot/benchmarks/ '
    'describe the published baseline. See raw/, processed/ and figures/ for this run.\n')
overview=(s/'benchmarks/README.md').read_text()
(r/'reproduction/commands.md').write_text(overview.replace('](','](../source_snapshot/benchmarks/'))
inv=json.loads((r/'processed/inventory.json').read_text())
required=['experiment_matrix.csv','logs/correctness.log','logs/validation.log','logs/smoke_test.log','environment/compile_commands.json','raw/requests.csv','REPORT.md']
for g,state in m['groups'].items():
    if state=='complete':
        required.append('raw/'+{'B7':'memory.csv','B8':'latency.csv.gz'}.get(g,g+'.json'))
        required.append('processed/'+{'B7':'memory_summary.csv','B8':'latency_summary.csv'}.get(g,'benchmark_summary.csv'))
for name in required:
    if not (r/name).stat().st_size:raise ValueError(name)
if m['settings']['full'] and not m['failures']:
    assert inv['benchmark_cases']==427 and inv['individual_runs']==427*m['settings']['repetitions']
    assert inv['memory_traces']==193 and inv['latency_samples']==2680000
figures=sorted(p.name for p in (r/'figures').glob('*.png'))
payloads=list((r/'raw').glob('recheck*.json'))+list((r/'raw').glob('isolated*.json'))
inv['supplemental_repetitions']=sum(x.get('run_type')=='iteration' for p in payloads for x in json.loads(p.read_text())['benchmarks'])
m['verified_counts']=inv
m['figures']=figures
m['analysis_note']='environment/source.sha256 lists files at measurement. Additional scripts and documentation are delivery material. SHA256SUMS covers archive contents.'
(r/'manifest.json').write_text(json.dumps(m,indent=2))
prefix='MyCppAllocator_V1_Benchmark'
target=b/(prefix+'.zip')
if target.exists() or not m['settings']['full']:target=b/(prefix+'_'+m['run_id']+'.zip')
if target.exists():target=target.with_name(target.stem+'_'+os.urandom(4).hex()+'.zip')
paths=[]
for p in sorted(r.rglob('*')):
    if p.is_symlink():raise ValueError(p)
    if not p.is_file() or p.name=='SHA256SUMS':continue
    if p.suffix not in {'.py','.cpp','.hpp','.md','.txt','.sh','.csv','.json','.log','.gz','.png','.sha256'}:raise ValueError(p)
    if any(x in p.parts for x in ('.git','__pycache__')):raise ValueError(p)
    paths.append(p)
with zipfile.ZipFile(target,'x',zipfile.ZIP_DEFLATED,compresslevel=6) as z:
    # analysis.log may still be open in the parent process.
    hashes=[]
    for p in paths:
        rel=p.relative_to(r).as_posix()
        data=p.read_bytes()
        hashes.append(hashlib.sha256(data).hexdigest()+'  '+rel)
        z.writestr(prefix+'/'+rel,data)
    z.writestr(prefix+'/SHA256SUMS','\n'.join(hashes)+'\n')
with zipfile.ZipFile(target) as z:
    assert z.testzip() is None
    for entry in hashes:
        h,rel=entry.split('  ',1)
        assert hashlib.sha256(z.read(prefix+'/'+rel)).hexdigest()==h
digest=sha(target)
target.with_suffix('.zip.sha256').write_text(digest+'  '+target.name+'\n')
print(target,target.stat().st_size,digest)
