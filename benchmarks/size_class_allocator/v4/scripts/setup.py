"""Isolate measured source trees and pin all study processes to CPU 20."""
from pathlib import Path
import os, subprocess as sp, json, shutil, hashlib, difflib, tarfile, io, time

src = Path(__file__).resolve().parents[1]
root = src.parents[2]
arms = ['V3','E1','E0','L1','L2','L4','L8','KeepNew']

def git(*args):
    return sp.check_output(['git','--no-optional-locks',*args],cwd=root)

def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def inventory(d):
    return {str(f.relative_to(d)):sha(f) for f in sorted(d.rglob('*')) if f.is_file()}

def snapshot(r):
    base=r/'source'
    if os.getenv('FROZEN'):
        shutil.copytree(Path(os.environ['FROZEN']),base)
        return
    base.mkdir()
    ref=git('rev-parse','v3.0.0^{commit}').decode().strip()
    info=dict(V3=ref, V4_HEAD=git('rev-parse','HEAD').decode().strip(),
              branch=git('branch','--show-current').decode().strip(),
              status=git('status','--short').decode(),production_diff=bool(git('diff','HEAD','--','include')))
    for name,args in {'git.diff':['diff','--binary'],'cached.diff':['diff','--cached','--binary'],
                      'status.txt':['status','--short','--branch','--untracked-files=all']}.items():
        (base/name).write_bytes(git(*args))
    with tarfile.open(fileobj=io.BytesIO(git('archive',ref,'include','tests','CMakeLists.txt'))) as f:
        f.extractall(base/'V3',filter='data')
    for part in ['include','tests']:
        shutil.copytree(root/part,base/'E1'/part)
    shutil.copy(root/'CMakeLists.txt',base/'E1')
    for rel in ['common','size_class_allocator/common','size_class_allocator/v2/workloads.hpp','size_class_allocator/v3/measurement.hpp']:
        file=root/'benchmarks'/rel
        dest=base/'shared'/rel
        dest.parent.mkdir(parents=True,exist_ok=True)
        if file.is_dir():shutil.copytree(file,dest)
        else:shutil.copy(file,dest)
    def header(v):return base/v/'include/mycppallocator/detail/page_pool.hpp'
    def patch(a,b):
        old=header(a).read_text().splitlines(True)
        new=header(b).read_text().splitlines(True)
        (base/(a+'-'+b+'.patch')).write_text(''.join(difflib.unified_diff(old,new,
            fromfile='a/include/mycppallocator/detail/page_pool.hpp',tofile='b/include/mycppallocator/detail/page_pool.hpp')))
    patch('V3','E1')
    v3=inventory(base/'V3/include'); v4=inventory(base/'E1/include')
    assert [f for f in v3 if v3[f]!=v4[f]]==['mycppallocator/detail/page_pool.hpp']
    original=header('E1').read_text()
    def edit(s,old,new):
        assert s.count(old)==1,old
        return s.replace(old,new)
    # E0 keeps the identical partial/full queues, with no empty ownership.
    e0=edit(original,'    PoolPage* empty_{nullptr};\n\n','')
    beginning=e0.index('            if(empty_==nullptr)')
    end=e0.index('\n        }',beginning)
    e0=e0[:beginning]+'''            auto* page=PoolPage::create(block_size_,*upstream_);
            push_back(available_,page);'''+e0[end:]
    beginning=e0.index('            if(empty_==nullptr)')
    end=e0.index('\n        }',beginning)
    e0=e0[:beginning]+'            PoolPage::destroy(page,*upstream_);'+e0[end:]
    beginning=e0.index('        if(empty_!=nullptr)')
    end=e0.index('\n    }',beginning)
    e0=e0[:beginning]+e0[end:]
    # KeepNew changes only the replacement branch.
    newer=edit(original,'            else\n            {\n                PoolPage::destroy(page,*upstream_);\n            }',
        '            else\n            {\n                PoolPage::destroy(empty_,*upstream_);\n                empty_=page;\n            }')
    for v in arms[2:]:
        shutil.copytree(base/'E1/include',base/v/'include')
        if v=='E0':s=e0
        elif v=='KeepNew':s=newer
        else:
            # The four list variants differ only by this compile-time limit.
            s=edit(original,'    PoolPage* empty_{nullptr};',
                '    PageList empty_;\n    std::size_t empty_count_{0};\n    static constexpr std::size_t retention_limit='+v[1:]+';')
            s=edit(s,'            if(empty_==nullptr)\n            {\n                auto* page=',
                '            if(empty_.head==nullptr)\n            {\n                auto* page=')
            s=edit(s,'                push_back(available_,empty_);\n                empty_=nullptr;',
                '                auto* page=empty_.head;\n                unlink(empty_,page);\n                --empty_count_;\n                push_back(available_,page);')
            s=edit(s,'            if(empty_==nullptr)\n            {\n                empty_=page;',
                '            if(empty_count_<retention_limit)\n            {\n                push_back(empty_,page);\n                ++empty_count_;')
            s=edit(s,'        if(empty_!=nullptr)\n        {\n            PoolPage::destroy(empty_,*upstream_);\n            empty_=nullptr;\n        }',
                '        clear(empty_);\n        empty_count_=0;')
        header(v).write_text(s)
        patch('E1',v)
    info['include_sha256']={v:hashlib.sha256(json.dumps(inventory(base/v/'include'),sort_keys=True).encode()).hexdigest() for v in arms}
    info['shared_files']=inventory(base/'shared')
    (base/'versions.json').write_text(json.dumps(info,indent=2))

def init(r):
    for d in ['environment','raw','logs','processed','figures','tmp']:
        (r/d).mkdir(parents=True,exist_ok=True)
    os.environ.update(TMPDIR=str(r/'tmp'),XDG_RUNTIME_DIR=str(r/'tmp'),MPLCONFIGDIR=str(r/'tmp/mpl'),XDG_CACHE_HOME=str(r/'tmp'),
        ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1',
        PYTHONDONTWRITEBYTECODE='1',LC_ALL='C')
    if os.geteuid()==0 or 20 not in os.sched_getaffinity(0):raise RuntimeError('Requires allowed CPU 20 and non-root')

def logcmd(r,cmd,name,required=True):
    cmd=list(map(str,cmd))
    with (r/'logs/commands.jsonl').open('a') as f:f.write(json.dumps(cmd)+'\n')
    with (r/name).open('ab') as f:
        rc=sp.run(cmd,stdout=f,stderr=sp.STDOUT).returncode
    if rc and required:raise RuntimeError(str(cmd)+' failed: '+name)

def environment(r):
    for k,v in {'cpu':'lscpu','topology':'lscpu -e','kernel':'uname -a','os':'cat /etc/os-release',
        'cpu20':'taskset -c 20 taskset -pc 0','compiler':'g++ -v','cmake':'cmake --version','ninja':'ninja --version',
        'glibc':'ldd --version','memory':'free -b','load':'uptime','perf':'perf --version','perf-list':'perf list',
        'atom-list':'perf list --unit cpu_atom','python':'python3 --version','page':'getconf PAGESIZE'}.items():
        logcmd(r,v.split(),'environment/'+k+'.txt',False)
    cpu=Path('/sys/devices/system/cpu/cpu20')
    atom=Path('/sys/devices/cpu_atom')
    paths=list(cpu.glob('cache/index*/*'))+[cpu/'cpufreq/scaling_governor',cpu/'cpufreq/scaling_cur_freq',
        cpu/'topology/thread_siblings_list',Path('/sys/devices/system/cpu/intel_pstate/no_turbo'),
        Path('/sys/devices/system/cpu/smt/active'),Path('/proc/sys/kernel/perf_event_paranoid'),atom/'type',atom/'cpus']
    details={str(p):p.read_text().strip() for p in paths if p.is_file()}
    details.update(start=time.strftime('%FT%T%z'),allowed=sorted(os.sched_getaffinity(0)))
    (r/'environment/details.json').write_text(json.dumps(details,indent=2))
    events=['cycles','instructions','branches','branch-misses','mem_load_uops_retired.l1_miss','mem_load_uops_retired_misc.l3_miss','dtlb_load_misses.walk_completed','LLC-load-misses']
    logcmd(r,['taskset','-c','20','perf','stat','-vv','-x',',','-e',','.join('cpu_atom/'+e+'/u' for e in events),'--','true'],'environment/selectors.txt',False)
    selectors=(r/'environment/selectors.txt').read_text()
    if '14900HX' in (r/'environment/cpu.txt').read_text() and (atom/'cpus').read_text().strip()=='16-31' and all(h in selectors for h in ['0x8d1','0x20d2','0xe08']):
        (r/'environment/atom_type').write_text((atom/'type').read_text())
    os.environ.pop('ATOM_TYPE',None)

def build(r):
    hint=Path(os.getenv('BENCHMARK_DIR',root.parent/'MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build'))
    if (hint/'benchmark.pc').exists():shutil.copy(hint/'benchmark.pc',r/'environment')
    for cfg in ['debug','sanitized','release']:
        print('Build',cfg,flush=True)
        options=['-G','Ninja','-DCMAKE_CXX_COMPILER=g++','-DCMAKE_BUILD_TYPE='+('Release' if cfg=='release' else 'Debug')]
        san='ON' if cfg=='sanitized' else 'OFF'
        for v in ['V3','E1']:
            dest=r/'build'/cfg/('tests'+v)
            log='logs/'+cfg+'-'+v+'-tests.log'
            logcmd(r,['cmake','-S',r/'source'/v,'-B',dest,*options,'-DBUILD_TESTING=ON','-DMYCPPALLOCATOR_ENABLE_SANITIZERS='+san],log)
            logcmd(r,['cmake','--build',dest,'--parallel','2'],log)
            logcmd(r,['ctest','--test-dir',dest,'--output-on-failure','--no-tests=error'],log)
        dest=r/'build'/cfg/'suite'
        args=['-Dbenchmark_DIR='+str(hint)] if hint.is_dir() else []
        log='logs/'+cfg+'-suite.log'
        logcmd(r,['cmake','-S',src,'-B',dest,*options,'-DBASE='+str(r/'source'),'-DSTUDY_SAN='+san,*args],log)
        logcmd(r,['cmake','--build',dest,'--parallel','2'],log)
        shutil.copy(dest/'compile_commands.json',r/'environment'/(cfg+'-flags.json'))
        for v in arms:
            logcmd(r,['taskset','-c','20',dest/v,'validate'],'logs/'+cfg+'-'+v+'-validate.log')
