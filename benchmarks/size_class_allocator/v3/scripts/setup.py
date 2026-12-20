"""Freeze inputs and build isolated executables. Invoke via run.py."""
from pathlib import Path
import os,subprocess as sp,json,shutil,hashlib,difflib,tarfile,io,platform,time

src=Path(__file__).resolve().parents[1]
root=src.parents[2]
arms=['V2','V3','K4','K8','Unchecked','Head']
def git(*args):
    return sp.check_output(['git','--no-optional-locks',*args],cwd=root)
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def inventory(d):
    return {str(f.relative_to(d)):sha(f) for f in sorted(d.rglob('*')) if f.is_file()}
def snapshot(r):
    base=r/'source'
    if os.getenv('FROZEN'):
        shutil.copytree(Path(os.environ['FROZEN']),base)
        return
    tag='v2.0.0' if sp.run(['git','rev-parse','--verify','--quiet','v2.0.0^{commit}'],stdout=sp.DEVNULL).returncode==0 else '4aa2d71'
    ref=git('rev-parse',tag+'^{commit}').decode().strip()
    base.mkdir()
    for name,args in {'git.diff':['diff','--binary'],'cached.diff':['diff','--cached','--binary'],
          'status.txt':['status','--short','--branch','--untracked-files=all']}.items():
        (base/name).write_bytes(git(*args))
    info=dict(V2=ref,ref=tag,V3_HEAD=git('rev-parse','HEAD').decode().strip(),
              branch=git('branch','--show-current').decode().strip(),dirty=bool(git('status','--porcelain')),
              production_diff=bool(git('diff','HEAD','--','include')))
    with tarfile.open(fileobj=io.BytesIO(git('archive',ref,'include','tests','CMakeLists.txt'))) as f:
        f.extractall(base/'V2',filter='data')
    for part in ['include','tests']:shutil.copytree(root/part,base/'V3'/part)
    shutil.copy(root/'CMakeLists.txt',base/'V3')
    for rel in ['common','size_class_allocator/common','size_class_allocator/v2/workloads.hpp']:
        f=root/'benchmarks'/rel
        d=base/'shared'/rel
        if f.is_dir():shutil.copytree(f,d)
        else:
            d.parent.mkdir(parents=True,exist_ok=True)
            shutil.copy(f,d)
    def files(v):return base/v/'include/mycppallocator'
    def diff(a,b):
        result=[]
        for p in sorted({p.relative_to(files(v)) for v in (a,b) for p in files(v).rglob('*.hpp')}):
            def read(v):
                f=files(v)/p
                return f.read_text().splitlines(True) if f.exists() else []
            result.extend(difflib.unified_diff(read(a),read(b),fromfile='a/include/mycppallocator/'+str(p),
                                                 tofile='b/include/mycppallocator/'+str(p)))
        (base/(a+'-'+b+'.patch')).write_text(''.join(result))
    diff('V2','V3')
    assert 'array<FixedBlockPool' in (files('V2')/'size_class_allocator.hpp').read_text()
    assert 'array<detail::PagePool' in (files('V3')/'size_class_allocator.hpp').read_text()
    for rel in ['detail/size_class.hpp','detail/pool_chunk.hpp','size_class_resource.hpp']:
        assert sha(files('V2')/rel)==sha(files('V3')/rel)
    guard='        if(cursor_==end_)\n        {\n            return nullptr;\n        }\n\n'
    assert guard in (files('V3')/'detail/pool_page.hpp').read_text()
    for v in arms[2:]:
        shutil.copytree(base/'V3/include',base/v/'include')
        f=files(v)/'detail'/('page_pool.hpp' if v=='Head' else 'pool_page.hpp')
        s=f.read_text()
        if v=='Head':
            old='            unlink(full_,page);\n            push_back(available_,page);'
            new='''            unlink(full_,page);
            page->next_=available_.head;
            if(available_.head) available_.head->prev_=page;
            else available_.tail=page;
            available_.head=page;'''
        elif v=='Unchecked':old,new=guard,''
        else:
            old='return block_size<=256?4096:8192;'
            new='(void)block_size;\n        return '+('4096' if v=='K4' else '8192')+';'
        assert s.count(old)==1
        f.write_text(s.replace(old,new))
        diff('V3',v)
    for v in arms:
        tree=inventory(base/v/'include')
        info[v+'_sha256']=hashlib.sha256(json.dumps(tree,sort_keys=True).encode()).hexdigest()
    (base/'versions.json').write_text(json.dumps(info,indent=2))

def init(r):
    for d in ['environment','raw','logs','assembly','processed','tmp','figures']:
        (r/d).mkdir(parents=True,exist_ok=True)
    os.environ.update(TMPDIR=str(r/'tmp'),MPLCONFIGDIR=str(r/'tmp/mpl'),XDG_CACHE_HOME=str(r/'tmp'),
        ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1',
        PYTHONDONTWRITEBYTECODE='1',LC_ALL='C')
    if os.geteuid()==0 or 20 not in os.sched_getaffinity(0):raise RuntimeError('Requires allowed CPU 20 and non-root')
def logcmd(r,cmd,name,required=True):
    cmd=list(map(str,cmd))
    with (r/'logs/commands.jsonl').open('a') as f:f.write(json.dumps(cmd)+'\n')
    with (r/name).open('ab') as f:
        rc=sp.run(cmd,stdout=f,stderr=sp.STDOUT).returncode
    if rc and required:raise RuntimeError(str(cmd)+' failed: '+name)
def env(r):
    for k,v in {'cpu':'lscpu','topology':'lscpu -e','kernel':'uname -a','os':'cat /etc/os-release',
        'cpu20':'taskset -c 20 taskset -pc 0','compiler':'g++ -v','cmake':'cmake --version','ninja':'ninja --version',
        'glibc':'ldd --version','memory':'free -b','load':'uptime','perf':'perf --version','perf-list':'perf list',
        'atom-list':'perf list --unit cpu_atom','python':'python3 --version','page':'getconf PAGESIZE'}.items():
        logcmd(r,v.split(),'environment/'+k+'.txt',False)
    atom=Path('/sys/devices/cpu_atom')
    cpus=(atom/'cpus').read_text().strip() if atom.exists() else ''
    topology=Path('/sys/devices/system/cpu/cpu20')
    extra={}
    for p in list(topology.glob('cache/index*/[ts]*'))+[topology/'cpufreq/scaling_governor',topology/'topology/thread_siblings_list',
        Path('/sys/devices/system/cpu/intel_pstate/no_turbo'),Path('/sys/devices/system/cpu/smt/active'),Path('/proc/sys/kernel/perf_event_paranoid'),
        Path('/sys/devices/cpu_core/cpus'),atom/'type',atom/'cpus',Path('/proc/sys/kernel/randomize_va_space')]:
        if p.is_file():extra[str(p)]=p.read_text().strip()
    extra['allowed']=sorted(os.sched_getaffinity(0))
    extra['start']=time.strftime('%FT%T%z')
    (r/'environment/details.json').write_text(json.dumps(extra,indent=2))
    probes=['cycles','instructions','branches','branch-misses','mem_load_uops_retired.l1_miss','mem_load_uops_retired_misc.l3_miss',
            'dtlb_load_misses.walk_completed','LLC-load-misses','L1-dcache-load-misses']
    selectors=','.join('cpu_atom/'+e+'/u' for e in probes)
    if shutil.which('perf'):
        logcmd(r,['taskset','-c','20','perf','stat','-vv','-x',',','-e',selectors,'--','true'],'environment/selectors.txt',False)
    trace=r/'environment/selectors.txt'
    if trace.exists() and cpus=='16-31' and '14900HX' in (r/'environment/cpu.txt').read_text():
        s=trace.read_text()
        if all(h in s for h in ['0x8d1','0x20d2','0xe08']):
            (r/'environment/atom_type').write_text((atom/'type').read_text())
    if 'ATOM_TYPE' in os.environ:del os.environ['ATOM_TYPE']

def build(r,regression=True,tests_only=False):
    base=r/'source'
    hint=Path(os.getenv('BENCHMARK_DIR',root.parent/'MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build'))
    if (hint/'benchmark.pc').exists():shutil.copy(hint/'benchmark.pc',r/'environment')
    for cfg in ['debug','sanitized','release']:
        print('Build',cfg,flush=True)
        common=['-G','Ninja','-DCMAKE_CXX_COMPILER=g++','-DCMAKE_BUILD_TYPE='+('Release' if cfg=='release' else 'Debug')]
        san='ON' if cfg=='sanitized' else 'OFF'
        if regression:
            for v in arms[:2]:
                b=r/'build'/cfg/('tests'+v)
                log='logs/'+cfg+'-'+v+'-tests.log'
                logcmd(r,['cmake','-S',base/v,'-B',b,*common,'-DBUILD_TESTING=ON','-DMYCPPALLOCATOR_ENABLE_SANITIZERS='+san],log)
                logcmd(r,['cmake','--build',b,'--parallel','2'],log)
                logcmd(r,['ctest','--test-dir',b,'--no-tests=error','--output-on-failure'],log)
        if tests_only:continue
        b=r/'build'/cfg/'suite'
        log='logs/'+cfg+'-build.log'
        args=['-Dbenchmark_DIR='+str(hint)] if hint.is_dir() else []
        logcmd(r,['cmake','-S',src,'-B',b,*common,'-DBASE='+str(base),'-DSTUDY_SAN='+san,*args],log)
        logcmd(r,['cmake','--build',b,'--parallel','2'],log)
        shutil.copy(b/'compile_commands.json',r/'environment'/(cfg+'-flags.json'))
        for v in arms:
            logcmd(r,['taskset','-c','20',b/v,'validate'],'logs/'+cfg+'-'+v+'-validate.log')
    if tests_only:return
    for v in ['V3','Unchecked','Head']:
        for symbol in ['page_path','direct_path']:
            logcmd(r,['objdump','-dC','-Mintel','--disassemble='+symbol,r/'build/release/suite'/v],'assembly/'+v+'-'+symbol+'.s')
