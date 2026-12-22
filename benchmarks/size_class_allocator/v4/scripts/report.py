"""Generate synchronized bilingual reports from a completed run's CSV files."""
from pathlib import Path
import csv,hashlib,json,statistics as st,sys

r=Path(sys.argv[1]).resolve()
data=r/'processed'
inventory=json.loads((data/'inventory.json').read_text())
versions=json.loads((r/'source/versions.json').read_text())
tables={}
for name in ('speed','memory','activity','latency','pmu','comparison'):
    with (data/(name+'.csv')).open() as f:tables[name]=list(csv.DictReader(f))

def get(table,arm,group,mode,work,n,field='median',phase='formal',api='Direct',order='FIFO',**extra):
    filters=dict(arm=arm,group=group,mode=mode,work=work,n=str(n),phase=phase,api=api,order=order,**extra)
    rows=[x for x in tables[table] if all(x[k]==v for k,v in filters.items())]
    if not rows and phase=="retest":return None
    assert rows,(table,filters)
    vals=[float(x[field]) for x in rows if x[field]!='NA']
    return st.median(vals) if vals else None

def f(x,digits=3):return 'N/A' if x is None else f'{x:,.{digits}f}'
def table(headers,rows):
    return '\n'.join(['| '+' | '.join(headers)+' |','| '+' | '.join('---' for _ in headers)+' |']+['| '+' | '.join(map(str,row))+' |' for row in rows])

def speed(v,g,m,w,n,**kw):return get('speed',v,g,m,w,n,**kw)
def mem(v,g,m,w,n,stage,field,**kw):return get('memory',v,g,m,w,n,field,stage=stage,**kw)
def act(v,g,m,w,n,field,**kw):return get('activity',v,g,m,w,n,field,**kw)
def lat(v,g,m,w,n,op,field,**kw):return get('latency',v,g,m,w,n,field,operation=op,**kw)
def pmu(v,g,m,w,n,event,**kw):return get('pmu',v,g,m,w,n,event=event,**kw)

main=['V3','E1']
pol=['V3','E0','E1','L1','L2','L4','L8']
repl=['E1','KeepNew']
def contrast(g,m,w,n,**kw):return [speed(v,g,m,w,n,**kw) for v in main]
def show_values(values,digits=3):return [f(x,digits) for x in values]
def cv(g,m,w,n,**kw):return [speed(v,g,m,w,n,field='cv_pct',**kw) for v in main]

# Shared numerical tables guarantee that both report versions use the same values.
base_table=table(['Arm','Limit','Representation','PagePool B','Allocator B'],[
    [v, 'unlimited' if v=='V3' else v[1:] if v[0] in 'EL' else '1',
     'Available List' if v=='V3' else 'None' if v=='E0' else 'Single pointer' if v in repl else 'Intrusive list + count',
     f(mem(v,'B3','Repeated','Fixed64A8',63,'drain','pool_size'),0) if v!='KeepNew' else f(mem(v,'B4','Cycle','Fixed64A8',64,'drain','pool_size'),0),
     f(mem(v,'B3','Repeated','Fixed64A8',63,'drain','alloc_size'),0) if v!='KeepNew' else f(mem(v,'B4','Cycle','Fixed64A8',64,'drain','alloc_size'),0)]
    for v in pol+['KeepNew']])
case_table=table(['Group','Speed','PMU','Trace','Latency'],
    [[g,*[inventory['cases'][k].get(g,0) for k in ('speed','pmu','trace','latency')]] for g in ['B1','B2','B3','B4','Control']])
allocation=table(['MixedAlignment · N=4096','V3 Direct','E1 Direct','V3 PMR','E1 PMR'],
    [[m,*show_values([speed(v,'B1',m,'MixedAlignment',4096,api=api) for api in ('Direct','PMR') for v in main])] for m in ('Interleaved','Warm','Cold','Churn')])
warm_details=table(['MixedAlignment Warm N=4096 · Direct','V3','E1'],[
    ['Million pairs/s',*show_values([speed(v,'B1','Warm','MixedAlignment',4096,field='units_s')/1e6 for v in main],2)],
    ['Instructions/pair',*show_values([pmu(v,'B1','Warm','MixedAlignment',4096,'instructions') for v in main],2)],
    ['Cycles/pair',*show_values([pmu(v,'B1','Warm','MixedAlignment',4096,'cycles') for v in main],2)],
    ['Minor faults/batch',*show_values([speed(v,'B1','Warm','MixedAlignment',4096,field='minor_round') for v in main],2)],
    ['Page allocations/batch',*show_values([act(v,'B1','Warm','MixedAlignment',4096,'page_allocs') for v in main],0)],
    ['Page returns/batch',*show_values([act(v,'B1','Warm','MixedAlignment',4096,'reclaimed') for v in main],0)]])
cold_faults=table(['MixedAlignment Cold N=4096','V3','E1'],
    [[field,*show_values(contrast('B1','Cold','MixedAlignment',4096,field=field),2)] for field in ('minor_round','major_round')])
paths=table(['64 B control','Scope','V3 ns/unit','E1 ns/unit','V3 instructions/unit','E1 instructions/unit'],
    [[m,unit,*show_values(contrast('B1',m,'Fixed64A8',n)),*show_values([pmu(v,'B1',m,'Fixed64A8',n,'instructions') for v in main],1)]
     for m,n,unit in [('NonEmpty',2,'CPU pair'),('Retained',1,'CPU pair'),('Reclaim',126,'wall return'),('Growth',126,'wall allocation'),('Cycle',64,'CPU pair')]])
path_counts=table(['64 B control','Arm','Page allocs','Page returns','Partial→empty','Empty reuse'],[
    [m,v,*show_values([act(v,'B1',m,'Fixed64A8',n,k) for k in ('page_allocs','reclaimed','partial_to_empty','empty_reused')],0)]
     for m,n in [('NonEmpty',2),('Retained',1),('Reclaim',126),('Growth',126),('Cycle',64)] for v in main])
tail_table=table(['MixedAlignment · N=4096','Arm','Operation','P50','P95','P99','P99.9','Max'],[
    [m,v,op,*show_values([lat(v,'B1',m,'MixedAlignment',4096,op,k) for k in ('p50','p95','p99','p999','maximum')],0)]
    for m in ('Warm','Churn') for v in main for op in ('allocate','deallocate')])
mem_table=table(['MixedAlignment · N=16384','Arm','Peak B','Drawdown B','Pages','Empty pages','Locked idle B','Reclaimed B','Drain B'],
    [[o,v,f(mem(v,'B2','Memory','MixedAlignment',16384,'peak','current',order=o),0),
      *show_values([mem(v,'B2','Memory','MixedAlignment',16384,'drawdown',k,order=o) for k in ('current','pages','empty','locked','reclaimed_bytes')],0),
      f(mem(v,'B2','Memory','MixedAlignment',16384,'drain','current',order=o),0)]
     for o in ('HighWater','LongLived','RandomHalf','Drain') for v in main])
growth_table=table(['MixedAlignment · N=16384','V3 ns/alloc','E1 ns/alloc','V3 new pages','E1 new pages'],[
    [o,*show_values(contrast('B2','Regrow','MixedAlignment',16384,order=o)),
     *show_values([act(v,'B2','Regrow','MixedAlignment',16384,'page_allocs',order=o) for v in main],0)]
    for o in ('HighWater','LongLived','RandomHalf')])
retention_table=table(['Arm','N=63 ns/pair','N=64 ns/pair','N=64 new pages/batch','N=1008 ns/pair','N=1008 new pages/batch','N=1008 drain B'],[
    [v,*show_values([speed(v,'B3','Repeated','Fixed64A8',n) for n in (63,64)]),
     f(act(v,'B3','Repeated','Fixed64A8',64,'page_allocs'),0),f(speed(v,'B3','Repeated','Fixed64A8',1008)),
     f(act(v,'B3','Repeated','Fixed64A8',1008,'page_allocs'),0),f(mem(v,'B3','Repeated','Fixed64A8',1008,'drain','current'),0)]
    for v in pol])
mixed_policy=table(['MixedAlignment Warm N=4096','Formal ns/pair','Retest ns/pair','New pages/batch','Minor faults/batch','Drain B'],[
    [v,f(speed(v,'B3','Warm','MixedAlignment',4096)),f(speed(v,'B3','Warm','MixedAlignment',4096,phase='retest')),
     f(act(v,'B3','Warm','MixedAlignment',4096,'page_allocs'),0),
     f(speed(v,'B3','Warm','MixedAlignment',4096,field='minor_round'),2),
     f(mem(v,'B3','Warm','MixedAlignment',4096,'drain','current'),0)] for v in pol])
cycles=table(['Repeated capacity+1 · CPU ns/pair','E1 formal','KeepNew formal','E1 retest','KeepNew retest'],[
    [w,*show_values([speed(v,'B4','Cycle',w,n,phase=phase) for phase in ('formal','retest') for v in repl])]
    for w,n in [('Fixed64A8',64),('Fixed320A8',26)]])
fixed320=table(['Fixed320A8 Repeated N=400','Formal ns/pair','Retest ns/pair','Minor faults/batch','Page allocs/batch','Drain B'],[
    [v,f(speed(v,'B3','Repeated','Fixed320A8',400)),f(speed(v,'B3','Repeated','Fixed320A8',400,phase='retest')),
     f(speed(v,'B3','Repeated','Fixed320A8',400,field='minor_round'),3),
     f(act(v,'B3','Repeated','Fixed320A8',400,'page_allocs'),0),
     f(mem(v,'B3','Repeated','Fixed320A8',400,'drain','current'),0)] for v in pol])
replacement_table=table(['320 B fixture','E1 formal','KeepNew formal','E1 retest','KeepNew retest'],[
    [m+' / '+o,*show_values([speed(v,'B4',m,'Fixed320A8',50,order=o,phase=phase) for phase in ('formal','retest') for v in repl])]
    for m in ('Replace','Reuse','Access') for o in ('Immediate','Between','After') if not(m=='Replace' and o=='After')])
upstream_table=table(['320 B nested upstream return · wall ns','E1 P50','KeepNew P50','E1 P99','KeepNew P99'],[
    [o,*show_values([lat(v,'B4','UpstreamFree','Fixed320A8',50,'event',k,order=o) for k in ('p50','p99') for v in repl],0)] for o in ('Immediate','Between')])
reuse_pmu=table(['320 B Reuse','Arm','Instructions/block','L1 misses/block','L3 misses/block','Walks/block'],[
    [o,v,*show_values([pmu(v,'B4','Reuse','Fixed320A8',50,e,order=o) for e in ('instructions','l1_miss','l3_miss','walk')])]
    for o in ('Immediate','Between','After') for v in repl])
formal=[x for x in tables['speed'] if x['phase']=='formal']
cvs=[float(x['cv_pct']) for x in formal if x['cv_pct']!='NA']
b1=[x for x in tables['comparison'] if x['phase']=='formal' and x['group']=='B1' and x['baseline']=='V3' and x['arm']=='E1']
better=sum(float(x['speedup'])>1 for x in b1)
worse=sum(float(x['speedup'])<1 for x in b1)
faults=sum(float(x['major_round'])>0 for x in formal)
pmu_valid=sum(int(x['valid']) for x in tables['pmu'])
pmu_total=sum(int(x['attempts']) for x in tables['pmu'])
pmu_pct=min((float(x['min_running_fraction']) for x in tables['pmu'] if x['min_running_fraction']!='NA'),default=0)*100
timers=show_values([lat(v,'Control','Timer','Clock',1,'timer','p50') for v in main],0)
formal_ops=inventory['latency_samples']['formal']['false']
retest_ops=inventory['latency_samples']['retest']['false']
control_samples=sum(x['true'] for x in inventory['latency_samples'].values())
v3_peak=mem('V3','B2','Memory','MixedAlignment',16384,'peak','current',order='HighWater')
e1_high=mem('E1','B2','Memory','MixedAlignment',16384,'drawdown','current',order='HighWater')
e1_long=mem('E1','B2','Memory','MixedAlignment',16384,'drawdown','current',order='LongLived')
e1_half=mem('E1','B2','Memory','MixedAlignment',16384,'drawdown','current',order='RandomHalf')
run=r.name
original=hashlib.sha256((r/"raw/speed-formal.jsonl").read_bytes()).hexdigest()=='23d98e02e11127ee6ad7f46175f809df1b4c28ff115bb781175dff6df182c883'
links='[Matrix](data/matrix.csv) · [Speed](data/speed.csv) · [PMU](data/pmu.csv) · [Memory](data/memory.csv) · [Activity](data/activity.csv) · [Latency](data/latency.csv) · [Inventory](data/inventory.json) · [Source](data/versions.json)'
links_zh='[矩阵](data/matrix.csv) · [速度](data/speed.csv) · [PMU](data/pmu.csv) · [内存](data/memory.csv) · [活动](data/activity.csv) · [延迟](data/latency.csv) · [清单](data/inventory.json) · [源码](data/versions.json)'

def figure(name,caption):return f'![{caption}](figures/{name}.png)'

def report(zh):
    t=lambda a,b:b if zh else a
    parts=[]
    def add(a):parts.append(a)
    def section(a,b):add('## '+t(a,b))
    add('# SizeClassAllocator V4 — '+t('Empty Page Reclamation','空页回收'))
    add('[English](README.md) · [简体中文](README.zh-CN.md)')
    add(links_zh if zh else links)
    add(t('[Environment](data/environment.txt) · [Measurement identity](data/measurement.json) · [Retest selection](data/selection.json)',
          '[环境记录](data/environment.txt) · [测量摘要](data/measurement.json) · [复测筛选](data/selection.json)'))
    if original:
        add(t('Final single-thread study. The original full archive is `build/benchmarks/v4/MyCppAllocator_V4_Benchmark.zip` (36,894,587 B; SHA-256 cf75119442e7a425ed0207b1ccef3e06bc979ab15def8545fe11c2925c8acfbe). The repository publishes summary tables, code and figures; individual latency samples, raw PMU and trace records remain in the local ZIP. Finalization recomputed all 11 processed files and 12 figures from that archive with identical bytes.',
              '单线程最终实验。原始完整归档为 `build/benchmarks/v4/MyCppAllocator_V4_Benchmark.zip`（36,894,587 B，SHA-256 cf75119442e7a425ed0207b1ccef3e06bc979ab15def8545fe11c2925c8acfbe）。仓库发布汇总表、代码及图表，逐操作延迟样本、原始 PMU 和轨迹记录保存在本地 ZIP 内。最终整理从归档复算 11 个处理文件、12 张图表，字节完全一致。'))
    add(t(
        f'This report describes run **{run}**. V4 changes page ownership and retention. Its objective is to reduce retained storage after demand falls, and quantify the cost of acquiring pages again. All comparisons remeasure the two source baselines with matched logical traces.',
        f'本报告记录 **{run}** 运行。V4 改变页面所有权与空页保留方式，目标是在需求下降后减少滞留内存，并量化再次申请 Page 的代价。所有版本均在相同逻辑轨迹下重新测量。'))
    section('Source and controls','源码与实验版本')
    add(t(
        f'V3 uses v3.0.0 ({versions["V3"]}). E1 is the unchanged V4 production tree ({versions["V4_HEAD"]}). All eight binaries have isolated includes. The ZIP contains production/test snapshots, the V3→E1 patch, minimal E1 variant patches, tree digests and compile commands. Mapping, alignment, page geometry and the nonpooled path are shared.',
        f'V3 使用 v3.0.0（{versions["V3"]}）。E1 是正式 V4 生产源码（{versions["V4_HEAD"]}）。八个二进制文件使用隔离头文件。ZIP 保存生产源码和测试快照、V3→E1 差异、E1 各变体最小补丁、源码摘要及编译命令。映射、对齐、页布局和非池化路径相同。'))
    add(base_table)
    add(t('E0 removes empty ownership. E1 keeps the older page on conflict. L1–L8 share one intrusive list/counter implementation with FIFO reuse and KeepOld. KeepNew differs from E1 only in which page is returned on conflict. V3 places both partial and empty pages in Available, so its selection rule also differs from all bounded policies. E1/L1 have equivalent logical semantics but different storage and generated code.',
          'E0 不保留空页。E1 冲突时保留旧页。L1–L8 使用同一侵入式链表及计数器实现，FIFO 复用，KeepOld。KeepNew 与 E1 仅在替换时归还哪一页不同。V3 将 Partial 和 Empty 共存于 Available 中，选择规则与有界策略也不同。E1/L1 的逻辑语义等价，元数据及生成代码有别。'))
    section('Environment and methods','环境与方法')
    add(t('Intel Core i9-14900HX, CPU 20 (E-core), L1D 32 KiB / 64 B lines / 8 ways / 64 sets, L2 4 MiB shared by CPUs 20–23, LLC 36 MiB, OS pages 4096 B. Arch Linux, GCC 16.2.1, C++20, Release -O3 -DNDEBUG, Google Benchmark barriers and custom timers. Kernel, libc, compiler options, sysfs power settings, perf selectors and exact commands are archived in environment/ and logs/. No system tuning was applied.',
          'Intel Core i9-14900HX，CPU 20（E-core），L1D 32 KiB / 64 B Line / 8 路 / 64 Set；20–23 共享 4 MiB L2，LLC 36 MiB，系统页 4096 B。Arch Linux，GCC 16.2.1，C++20，Release -O3 -DNDEBUG，采用 Google Benchmark 屏障及自定义计时。内核、libc、编译参数、sysfs 调频、perf 选择器及实际命令保存在 environment/ 和 logs/。未调整系统设置。'))
    if original:
        add(t('Kernel 6.18.64-1-lts; glibc 2.44; powersave; Turbo allowed; global SMT active, CPU 20 sibling list 20. Available memory at capture was 5,067,567,104 B out of 16,356,089,856 B. Raw command logs and per-process measurements retain the actual environment.',
          '内核 6.18.64-1-lts，glibc 2.44，powersave，允许 Turbo，全局 SMT 开启，CPU 20 同胞列表仅包含 20。采集时总内存 16,356,089,856 B，可用 5,067,567,104 B。原始命令和逐进程测量记录实际环境。'))
    add(case_table)
    add(t(
        f'Formal speed processes: {inventory["speed_processes"]["formal"]:,}; independent retest speed processes: {inventory["speed_processes"]["retest"]:,} ({inventory["speed_retest_sets"]} matched sets). PMU: {inventory["pmu_processes"]:,} processes; tracking: {inventory["trace_processes"]:,} processes, {inventory["snapshots"]:,} snapshots. Latency processes formal / retest: {inventory["latency_processes"]["formal"]:,} / {inventory["latency_processes"]["retest"]:,}, with {formal_ops:,} / {retest_ops:,} operation or isolated event samples and {control_samples:,} timer controls in total.',
        f'正式速度进程 {inventory["speed_processes"]["formal"]:,}，独立复测 {inventory["speed_processes"]["retest"]:,}（{inventory["speed_retest_sets"]} 组）。PMU {inventory["pmu_processes"]:,} 个进程，追踪 {inventory["trace_processes"]:,} 个进程、{inventory["snapshots"]:,} 个快照。正式/复测延迟进程为 {inventory["latency_processes"]["formal"]:,} / {inventory["latency_processes"]["retest"]:,}，分别取得 {formal_ops:,} / {retest_ops:,} 个操作或独立事件样本，空计时对照合计 {control_samples:,} 个。'))
    add(t('V3 and V4 passed all Debug, Release and ASan+UBSan regression suites (113/113 and 117/117). All eight arms validated all 20 classes, FIFO/retention/actual upstream return identities, disjoint live blocks, payload integrity, failure recovery and all-class bounds. Debug and sanitized short traces passed. The complete formal matrix passed smoke. The Catch2 listing initially needed XDG_RUNTIME_DIR redirected to the run temporary directory because the sandbox could not write /run/user/1000; the retry passed.',
          'V3、V4 在 Debug、Release 及 ASan+UBSan（启用泄漏检测）下全量通过 113/113、117/117。八个版本验证全部 20 类、FIFO/保留/真实上游归还身份、存活区间不重叠、载荷、异常恢复及总保留量。Debug 和 Sanitizer 短轨迹通过，完整正式矩阵 Smoke 通过。Catch2 初次列举测试时沙箱无法写入 /run/user/1000，改用运行目录内的 XDG_RUNTIME_DIR 后重试通过。'))
    add(t('Fixed seed 42 and V3 request definitions. Uniform, Random8, Skewed and MixedAlignment follow the V2/V3 generator. Each matched set rotates arm order and shuffles sets per repetition. Standard speed measures at least 100 ms cumulative thread CPU time per process, five processes per cell; Cold creates/destroys each allocator outside timing. Warm and Repeated warm once and continue without release. Churn maintains N live slots and replays the same 4096 replacement positions per epoch. An allocation/return pair is one unit, as is a return/allocation replacement.',
          '固定种子 42，并沿用 V3 请求定义。Uniform、Random8、Skewed、MixedAlignment 复用 V2/V3 生成器。每轮随机打乱对照组，组内轮换版本。普通速度每进程累计线程 CPU 时间至少 100 ms，每格 5 个独立进程。Cold 的构造析构位于计时外。Warm 与 Repeated 预热一次后持续运行，轮间不 release。Churn 保持 N 个活跃槽位，每轮重放固定 4096 个替换位置。一次申请归还或释放再申请计一个 pair。'))
    add(t('Isolated Reclaim/Growth/Replace/Reuse/Access use 2,048 fresh fixtures per speed process and monotonic wall intervals. Regrow uses 48 fresh high-water fixtures, reporting time per reallocated object. Initialization, scratch preparation, prior frees and destruction are excluded. Reuse and Access measure a batch of n blocks, dividing speed time by n; single latency observations remain entire event/batch ns. The fault probe brackets measured work, outside its clock interval. The control timer uses the same clock and compiler barrier. Short events are sensitive to this overhead.',
          'Reclaim/Growth/Replace/Reuse/Access 每速度进程执行 2,048 个独立新夹具，采用单调时钟墙钟区间。Regrow 采用 48 个高水位新夹具，按重新申请对象数归一化。初始化、辅助存储准备、此前归还和析构均排除。Reuse、Access 测 n 个块的整批耗时，速度除以 n，独立延迟样本仍为整次事件/整批 ns。缺页探针环绕测量工作，位于时钟区间之外。空计时与事件使用同一时钟和编译器屏障，短事件受其开销影响。'))
    add(t(f'Latency uses independent processes and preallocated arrays, split allocate/deallocate intervals for regular workloads (32,768 of each per process), 8,192 raw event samples per isolated condition. Empty timer P50 V3/E1 = {timers[0]}/{timers[1]} ns. Percentiles use nearest rank on concatenated samples, with no removal or timer subtraction. Speed median, mean, sample SD and CV are computed across processes. Formal median CV={st.median(cvs):.2f}%; {sum(x>5 for x in cvs)}/{len(cvs)} cases exceed 5%. {faults} formal cells report nonzero median major faults.',
          f'延迟使用独立进程及预分配数组，普通负载分别记录申请/释放区间（每进程各 32,768 个），独立事件每进程 8,192 个。V3/E1 空计时 P50 = {timers[0]}/{timers[1]} ns。合并原始样本后按最近秩计算百分位，不剔除、不扣时钟开销。速度 median、mean、样本 SD 及 CV 在进程间计算。正式 CV 中位数 {st.median(cvs):.2f}%，{sum(x>5 for x in cvs)}/{len(cvs)} 格大于 5%；{faults} 格正式结果的主缺页中位数非零。'))
    add(t(f'Separate PMU processes use user-mode perf_event_open groups selected against the Atom perf stat probe. Three processes per cell, 131,072 ordinary units or 512 isolated fixtures (16 Regrow) per group; rounding up complete batches is recorded. {pmu_valid:,}/{pmu_total:,} event observations valid, minimum valid running fraction {pmu_pct:.1f}%. Raw counts are scaled by enabled/running and divided by counted units. The retired load miss events (0x8d1 and 0x20d2) and completed load walks (0xe08) have distinct meanings. Completed walks are only translation misses requiring page walks. Isolated-event PMU enable/disable calls bracket the event and add user-mode instrumentation instructions.',
          f'独立 PMU 进程使用 Atom perf stat 探测核对的用户态 perf_event_open 事件组。每格 3 个进程，每组 131,072 个普通单位或 512 个独立夹具（Regrow 为 16 个），完整批次向上取整并记录。{pmu_valid:,}/{pmu_total:,} 个事件观测有效，最小有效运行比例 {pmu_pct:.1f}%。原始计数按 enabled/running 缩放再除以实际单位数。退休加载 miss（0x8d1、0x20d2）和加载完成页表遍历（0xe08）定义不同。Completed Walks 只涵盖需要页表遍历的转换 miss。独立事件的 PMU 启停在区间两端，会增加用户态插桩指令。'))
    add(t('Automatic retests select any comparison with CV >5%, extreme median ratio >2 or overlapping process ranges. Targeted checks include B4, B1 isolated events and MixedAlignment Cold. Retest all members of the selected set for five more processes. Retest latency covers selected conditions, B4 and the timers. Selection reasons are in data/selection.json. Phase summaries remain separate.',
          '自动复测选择 CV >5%、中位数最大/最小比 >2 或逐进程区间重叠的对照。定向复测包含 B4、B1 独立事件及 MixedAlignment Cold。入选组全部成员再运行五个进程。延迟复测包含入选条件、B4 及计时器。筛选原因见 data/selection.json，各阶段独立汇总。'))
    section('B1 · Allocation and return','B1 · 分配与释放')
    add(t(f'Across {len(b1)} matched formal B1 speed conditions, E1 has a lower median in {better}, a higher median in {worse}, with remaining equal. Different paths have different denominators. The following matched batch timings are CPU ns/pair.',
          f'B1 共 {len(b1)} 组正式速度对照，E1 中位数较低 {better} 组，较高 {worse} 组，其余相等。各路径分母不同。下表为匹配的 CPU ns/pair。'))
    add(allocation);add(figure('allocation','Allocation throughput'));add(warm_details)
    if original:
        add(t('MixedAlignment Interleaved has zero allocations or returns upstream after warmup on both arms. Its 4,096 pairs each empty and reuse a page; E1 also moves each page between the partial list and the retained pointer. The selected MixedAlignment N=4096 Churn trace has zero page acquisition, reclamation or empty transitions in all eight observed post-warm epochs. Its Direct times and tails remain close; the PMR times differ slightly. These results bound the observed overhead of the extra empty check under occupied capacity.',
              'MixedAlignment Interleaved 两版预热后均没有上游申请或归还，4,096 对操作均使页面变空再复用；E1 还在 Partial List 与保留指针间迁移 Page。受测 MixedAlignment N=4096 Churn 在预热后观察的八轮内均无页面增长、回收或变空转换，Direct 耗时及尾延迟接近，PMR 耗时略有差异。这些结果说明容量持续占用时新增 Empty 检查的实际开销较小。'))
    add(cold_faults)
    add(t(
        f'MixedAlignment Warm Direct rises from {f(speed("V3","B1","Warm","MixedAlignment",4096))} to {f(speed("E1","B1","Warm","MixedAlignment",4096))} ns/pair. Retest: {f(speed("V3","B1","Warm","MixedAlignment",4096,phase="retest"))}/{f(speed("E1","B1","Warm","MixedAlignment",4096,phase="retest"))}. E1 acquires and returns 170 extra pages per batch, with about 517 minor faults versus near zero on V3. Cold has similar fault counts across versions, while E1 does much of the upstream return during the timed drain (V3 returns at destruction outside timing).',
        f'MixedAlignment Warm Direct 从 {f(speed("V3","B1","Warm","MixedAlignment",4096))} 升至 {f(speed("E1","B1","Warm","MixedAlignment",4096))} ns/pair，复测 {f(speed("V3","B1","Warm","MixedAlignment",4096,phase="retest"))}/{f(speed("E1","B1","Warm","MixedAlignment",4096,phase="retest"))}。E1 每批额外申请、归还 170 页，约 517 次次缺页，V3 接近零。Cold 两版缺页接近，E1 把大量上游归还成本放在计时内的 Drain，V3 在计时外析构时归还。'))
    add(t('With V4, Warm describes a pre-used allocator. Additional upstream calls after a large batch are part of the retention policy and included in timing. Cold begins with zero owned pages while OS and upstream heap state may be warm. V4 returns excess empty pages inside the measured drain, whereas part of the V3 return work occurs during destruction outside timing. A complete allocator lifecycle would require a different timing boundary. Fault counts are per complete measured round.',
          'V4 的 Warm 表示已使用过的分配器。大批量归还后的额外上游申请属于保留策略成本并计入时间。Cold 从零持有页开始，操作系统及上游堆可能已经预热。V4 在计时内 Drain 归还多余空页，V3 部分归还成本发生在计时外析构阶段。完整分配器生命周期需采用不同计时边界。缺页计数按完整测量轮归一化。'))
    add(paths);add(figure('paths','Controlled page paths'));add(path_counts)
    add(t('NonEmpty maintains two live 64/320 B blocks and replaces the last, so a return never empties the page. Retained maintains one live block and forces a Partial→Empty→Partial cycle on every pair. Each observed epoch is 4096 pairs with zero upstream calls. Reclaim prepares two full pages, drains A then all but the last block of B, and times that last return. Growth performs that replacement, fills one page, then times one more allocation. V3 has existing capacity for the Growth control. Cycle repeatedly fills capacity+1 blocks then drains, without a release between rounds; it includes both growth and reclamation costs. Path differences include branches, list and upstream changes together.',
          'NonEmpty 维持两个 64/320 B 活跃块并替换末块，释放不会使页面变空。Retained 保持一个活跃块，每对操作触发 Partial→Empty→Partial。每个观察轮均为 4096 对，零上游调用。Reclaim 准备两个满页，清空 A，再释放 B 除最后一块之外的所有块，计时最后归还。Growth 完成上述替换，填满一个页，然后计时再申请一块。V3 的 Growth 对照仍持有原有容量。Cycle 反复申请 capacity+1 个块再全部归还，轮间不 release，包含增长及回收成本。路径差异同时包含分支、链表和上游变化。'))
    add(t('Per-operation latency (wall ns):','逐操作延迟（墙钟 ns）。'));add(tail_table);add(figure('tails','Allocation and return tails'))
    if original:
        add(t('In 64 B NonEmpty, the direction of the small time gap differs from the instruction count, and E1 formal CV exceeds 5%. Retained adds roughly 40 instructions/pair and raises time from 6.780 to 9.661 ns. Reclaim/Growth measure single events close to the timer floor, so the PMU counts and actual upstream return identity are important context. The Warm allocation P99/P99.9 increase from 40/46 to 2,251/3,553 ns and return from 34/38 to 747/1,994 ns. The retest E1 allocation P99/P99.9 are 2,262/3,586 and return 750/2,017 ns. Churn tails remain similar in the selected mixed-size trace, where capacity mostly stays occupied.',
          '64 B NonEmpty 的微小耗时差方向与指令数不一致，E1 正式 CV 超过 5%。Retained 增加约 40 条指令/pair，耗时由 6.780 升至 9.661 ns。Reclaim/Growth 为接近计时器开销的单事件测量，必须结合 PMU 与实际归还身份。Warm 申请 P99/P99.9 从 40/46 升至 2,251/3,553 ns，释放从 34/38 升至 747/1,994 ns。E1 复测申请 P99/P99.9 为 2,262/3,586，释放为 750/2,017 ns。所选混合 Churn 的容量大多持续占用，尾延迟保持接近。'))
    section('B2 · Memory lifecycle','B2 · 内存生命周期')
    add(t('Independent tracking wraps the same allocator through PMR. Upstream spans carry unique allocation IDs. The reference model uses the actual block-to-page mask plus an independent class/capacity calculation, records used counts, verifies FIFO and exact deallocation identity after each operation, and checks every snapshot. Occupancy entries in raw/trace-formal.jsonl contain allocation ID, upstream base address, class size and live count. Absolute addresses vary with ASLR and tracking overhead.',
          '独立追踪通过 PMR 调用同一分配器。上游区间具有唯一申请 ID。参考模型结合块到页的地址掩码及独立类别/容量计算，记录占用，逐操作验证 FIFO 与归还身份，并核对每个快照。raw/trace-formal.jsonl 的 occupancy 项包含申请 ID、上游基址、类别大小及活跃块数。绝对地址受 ASLR 和追踪开销影响。'))
    add(t('Current upstream bytes = requested pooled live bytes + class rounding + idle block bytes + inline headers + page tails + bypass allocation bytes. Live block bytes = requested + rounding. Locked idle bytes are a subset of idle in nonempty pages. Empty bytes include entire retained empty pages. Utilization = total requested live bytes (including bypass requests) / outstanding upstream bytes. Zero denominators use N/A. Static objects, untracked dynamic metadata, allocator overhead and RSS are separate.',
          '当前上游字节 = 池化存活请求字节 + 类别取整 + 闲置块字节 + 内嵌页头 + 页尾 + 非池化申请字节。存活块字节 = 请求 + 取整。Locked Idle 是非空页中闲置块的子集，Empty Bytes 包含完整保留空页。利用率为总存活请求（含非池化）/ 上游持有字节，零分母 N/A。静态对象、未追踪动态元数据、堆管理开销和 RSS 单独考虑。'))
    add(t('Lifecycle records Initial (empty allocator), Peak, Drawdown, Idle (unchanged snapshot, no artificial sleeping), Regrowth, Drain and Release. HighWater keeps the first N/32; LongLived retains every 32nd; RandomHalf uses V3 seed-42 permutation to keep half; Drain releases all. Regrowth reissues the original freed request slots. Interleaved, batch and churn traces separately record warm/steady/drain; Churn observes eight epochs after warmup.',
          '生命周期记录 Initial（空分配器）、Peak、Drawdown、Idle（无操作的快照，不人为休眠）、Regrowth、Drain、Release。HighWater 保留前 N/32 个，LongLived 每 32 个保留一个，RandomHalf 使用 V3 的种子 42 排列保留一半，Drain 全部归还。Regrowth 重放原释放槽位。交替、批量、Churn 另记录 warm/steady/drain，Churn 在预热后观察八轮。'))
    add(mem_table);add(figure('lifecycle','Lifecycle upstream storage'))
    add(t(f'At the 16,384-object peak both baselines hold {f(v3_peak,0)} B. E1 drawdown retains {f(e1_high,0)} B for HighWater ({100*(1-e1_high/v3_peak):.2f}% below peak), {f(e1_long,0)} B for LongLived ({100*(1-e1_long/v3_peak):.2f}% below peak), and {f(e1_half,0)} B for RandomHalf. The scattered survivors lock many partially occupied pages. The fully drained E1 allocator holds 98,304 B across 20 classes: 16 × 4,096 + 4 × 8,192. Sparse class activation keeps less. For this peak, 4,628,480 B (97.92%) has been returned upstream by drain; release returns the rest.',
          f'16,384 对象峰值两版均持有 {f(v3_peak,0)} B。E1 降水位后 HighWater 持有 {f(e1_high,0)} B（比峰值低 {100*(1-e1_high/v3_peak):.2f}%），LongLived 持有 {f(e1_long,0)} B（低 {100*(1-e1_long/v3_peak):.2f}%），RandomHalf 持有 {f(e1_half,0)} B。分散存活对象锁住大量非空页。E1 全部对象 Drain 后 20 类合计持有 98,304 B，可由 16 × 4,096 + 4 × 8,192 推导；稀疏类别会更低。对应本场景峰值，Drain 已向上游归还 4,628,480 B（97.92%），release 归还其余容量。'))
    add(figure('composition','Page capacity decomposition'));add(growth_table)
    if original:
        add(t('HighWater actually returns 675 pages, LongLived returns 356, and RandomHalf returns none at drawdown; the sole empty RandomHalf page fits E1’s allowance. The regrowth cost follows this distinction broadly. RandomHalf isolated speed reverses ranking in the retest (V3 13.410 vs E1 18.734 ns/alloc, both CV above 30%); its relative timing remains inconclusive despite exactly matching page growth counts.',
          'HighWater 降水位实际归还 675 页，LongLived 归还 356 页，RandomHalf 未归还；唯一空页未超过 E1 上限。重新增长成本大体体现该差异。RandomHalf 的独立速度复测排名反转（V3 13.410、E1 18.734 ns/alloc，CV 均超过 30%），尽管页面增长次数完全一致，其相对耗时仍不可靠。'))
    add(t('Regrow includes only the allocation of freed slots, with the original peak and drawdown established outside the interval. Retaining more empty pages avoids some allocation calls but raises idle storage. Returning pages upstream does not guarantee that the OS immediately reclaims physical memory.',
          'Regrow 仅计时已释放槽位的重新申请，初始峰值和降水位在区间外建立。保留更多空页可减少部分申请调用，同时增加滞留容量。归还上游后操作系统未必立即回收物理内存。'))
    section('B3 · Retention limits and representation','B3 · 保留上限与管理结构')
    add(t('Repeated batches use 1/2/4/8/16 full pages plus the 1-page and 8-page boundaries at +1 block, for 64 B and 320 B classes. The retention list arms have identical structure and FIFO selection; E1 and L1 are semantically equivalent. Trace activity reports four post-warm batches and per-batch deltas. The 64 B capacity is 63 blocks and the 320 B capacity is 25. Each ordinary round returns every allocated block in creation order.',
          'Repeated Batch 使用 64 B、320 B 类别的 1/2/4/8/16 个满页，以及 1 页和 8 页后加 1 块的边界。链表变体结构与 FIFO 选择相同，E1/L1 逻辑等价。追踪记录预热后 4 批及逐批增量。64 B 容量为 63 块，320 B 容量为 25 块，每轮按创建顺序归还全部对象。'))
    add(retention_table);add(figure('retention_speed','Repeated batch time'));add(figure('retention_space','Retained space and upstream calls'));add(figure('representation','Single-pointer and list representation'))
    add(fixed320)
    add(mixed_policy);add(figure('mixed_retention','Mixed workload capacity and faults'))
    if original:
        add(t('Across the tested Fixed64A8 repeated batches, the median minor faults per batch remain near zero for all capacities, including E0 and E1 where upstream page calls continue. For Fixed320A8 (8 KiB pages), N=400 gives about 32, 28, 24, 16 and 0 faults per batch for E0/E1/L2/L4/L8, respectively. L8 still allocates eight pages per batch. Page sizes, alignments, heap layout, coalescing of freed chunks, first-touch and glibc release/reuse policy may jointly affect the result. The experiment neither observed a particular trim operation nor established that larger pages cannot reuse mapped physical pages. A separate heap-policy study could investigate trim thresholds.',
              '受测 Fixed64A8 Repeated Batch（4 KiB Page）的所有保留策略每批次缺页中位数均接近零，包括持续进行上游申请释放的 E0/E1。Fixed320A8（8 KiB Page）N=400 时，E0/E1/L2/L4/L8 分别约为每批 32、28、24、16、0 次缺页，L8 仍需每批申请 8 页。Page Size、Alignment、底层堆布局、空闲 Chunk 合并、首次触碰及 glibc 回收/复用策略可能共同影响结果。本轮未观测具体 trim 操作，也未确定较大页面无法复用已建立的物理页映射。trim threshold 可作为后续独立堆策略研究方向。'))
        add(t('L4 is a useful measured compromise for MixedAlignment Warm: 16.226 ns/pair at 290,816 B retained, versus L8 at 15.600 ns/pair and 499,712 B. For Fixed320A8 N=400, L8 still has a substantial measured speed advantage over L4 (10.699 vs 55.212 ns/pair, consistent retests). E1 and L1 exhibit equal page counts, but L1 owns an extra list tail and count and maintains links at the empty-page boundary. Its 1,472 B allocator is larger than E1’s 1,152 B. Different code layout and upstream effects can also influence the measured gap.',
              'MixedAlignment Warm 中 L4 是该测量下较好的折中，16.226 ns/pair、保留 290,816 B，L8 为 15.600 ns/pair、499,712 B。Fixed320A8 N=400 时 L8 相较 L4 仍具有明显耗时优势（10.699 对 55.212 ns/pair，复测方向一致）。E1、L1 页数一致，L1 额外持有尾指针及计数器，并在空页转换时维护链表链接。其分配器大小 1,472 B，高于 E1 的 1,152 B。代码布局和上游行为也可能影响耗时差异。'))
    if original:
        add(t('For the 64 B one-page boundary, E1 and L1 need one new page when N rises from 63 to 64, while L2 and larger reuse two retained pages. For 320 B N=400, E1, L4 and L8 measure 83.264, 55.212 and 10.699 ns/pair; their retests preserve this pattern. In MixedAlignment Warm at N=4096, L4 and L8 still acquire 135 and 100 pages per round, but minor faults reach zero and time drops sharply. Retests preserve this nonlinear effect. Aligned heap allocation and page first-touch/reuse are plausible contributors; the exact libc policy or heap layout has not been isolated.',
          '64 B 的单页边界上，N 从 63 增至 64 时 E1/L1 每轮需一页新容量，L2 及更高策略可复用两个保留页。320 B N=400 时 E1/L4/L8 为 83.264、55.212、10.699 ns/pair，复测保持这一模式。MixedAlignment Warm N=4096 中 L4、L8 每轮仍申请 135、100 页，但次缺页降为零、时间骤降，复测保持这种非线性效应。对齐的堆申请及首次触碰/物理页复用可能贡献差异，尚未隔离具体 libc 策略或堆布局。'))
    add(t('The measured page acquisition count changes when the number of pages exceeds the retention limit. The corresponding speed changes can also depend on upstream allocation, deallocation, caching and page faults. E1 and L1 share the same retained bytes/calls in these traces but differ in object size and generated code. No universal optimal capacity is implied; the appropriate limit depends on batch size, idle duration and memory budget.',
          '当单轮页数超过保留上限时，实际增长次数发生变化，速度差还可能与上游申请、归还、缓存及缺页有关。E1 和 L1 在这些轨迹中保留字节与调用次数相同，但对象大小和代码生成有别。保留容量应根据批量规模、空闲期间和内存预算权衡，当前数据无法确定普适最优值。'))
    section('B4 · KeepOld vs KeepNew','B4 · 保留旧页与保留新页')
    add(t('E1 and KeepNew each own at most one empty page. The fixture first fills and initializes two pages, A and B. A is drained first, then B except the last block. The measured replacement is the last B return, which causes exactly one upstream return. KeepOld retains allocation ID A; KeepNew retains B. The actual return identity and reuse owner are verified in tracking. Immediate uses no extra interference; Between sweeps one byte per cache line in a preallocated 256 KiB buffer between A and B drains; After sweeps the same buffer after replacement before reuse. All other work is identical.',
          'E1 与 KeepNew 均最多持有一个空页。先填满并初始化 A、B 两页，先清空 A，再清空 B 除最后一块。测量的替换是 B 的最后归还，确实触发一次上游归还。KeepOld 保留申请 ID A，KeepNew 保留 B，追踪验证真实归还及复用归属。Immediate 无额外干扰；Between 在 A/B 清空之间扫描预分配 256 KiB 缓冲区的每条 Cache Line 一字节；After 在替换完成后、复用前扫描同一缓冲区。对照逻辑一致。'))
    add(t('Replace values below are wall ns per last return. Reuse and Access are wall ns per block averaged over one whole retained-page event. Access runs after reallocation, initializes the payload with memset and observes a checksum. The nested upstream P50/P99 measure the actual deallocation through a separately timed forwarding resource. They cannot be subtracted from the complete return time to derive a precise list cost.',
          '下表 Replace 以最后一次归还的墙钟 ns 计，Reuse、Access 为整页事件按块数归一化的墙钟 ns/块。Access 在重新分配后执行 memset 初始化及校验和观测。嵌套 Upstream P50/P99 通过独立计时的转发 Resource 测真实归还耗时，不能直接从完整归还减去以推导精确链表成本。'))
    add(replacement_table);add(upstream_table);add(figure('replacement','Replacement and upstream return'));add(figure('reuse','Reuse and payload access'));add(reuse_pmu);add(figure('reuse_pmu','Reuse PMU counters'));add(cycles)
    if original:
        add(t('For 320 B, KeepNew improves reuse after Between interference (4.150 vs 4.559 wall ns/block, retest 4.193 vs 5.041), but Immediate reuse and Access are close. Replace Immediate and both capacity+1 Cycle cases favor KeepOld in formal and retest results. The retired L1 load miss contrast between policies is small compared with the increase caused by cache interference itself. The observed reuse gain is therefore conditional and does not establish a net lifecycle benefit for KeepNew.',
          '320 B 下 KeepNew 在 Between 干扰后的复用更快（4.150 对 4.559 墙钟 ns/块，复测 4.193 对 5.041），Immediate 复用和 Access 接近。Replace Immediate 及两组 capacity+1 Cycle 的正式和复测均支持 KeepOld。两种策略的退休 L1 miss 差距远小于干扰本身带来的增长。观测到的复用收益具有条件性，尚不足以确认 KeepNew 的完整生命周期净收益。'))
    add(t('The recently emptied page may have hotter blocks or metadata, and the older page may have less favorable locality when returned to the upstream. Those are hypotheses; the cache/TLB counters do not establish a general locality advantage. Both policies also release a different aligned upstream allocation and can change heap behavior. Counter and timing passes are separate executions; a relative winner can change with page size, interference and phase. This experiment evaluates time locality under two fixed page histories and does not establish a general LRU policy or spatial-locality effect.',
          '最近清空的页可能保有更热的块或元数据，归还较旧页时的局部性也可能较差。这些属于待验证推测，Cache/TLB 计数不足以证明普适局部性优势。两种策略归还的上游对齐分配也不同，可能改变堆行为。计数与计时为分离执行，排名可能随 Page Size、干扰和阶段变化。此实验研究两种确定页历史中的时间局部性，尚不足以推导一般 LRU 策略或空间局部性效应。'))
    section('Limitations and reproduction','限制与复现')
    add(t('Single thread and host; CPU affinity leaves shared-cache neighbors, interrupts, frequency and ASLR uncontrolled. Upstream behavior remains libc-dependent. Clocks and tracking influence execution, especially isolated tiny events. PMU counters are user-mode observations with separate phases; missing events are N/A. The raw latency values include timer overhead and all outliers. Five process observations bound precision. The complete formal and retest data, including unfavorable results, are preserved.',
          '单线程、单机。CPU Affinity 仍受共享 Cache 相邻核心、中断、频率与 ASLR 影响。Upstream 行为依赖 libc。时钟及追踪会影响执行，短事件尤其明显。PMU 为分阶段用户态观测，缺失记 N/A。原始延迟保留时钟开销及所有异常值。五次进程采样的估计精度有限。全部正式与复测数据均保存，包括不利结果。'))
    add(t('From repository root, run with CPU 20 allowed. Dependencies are GCC/C++20, CMake, Ninja, Catch2 3, Google Benchmark 1.9+, Python 3.12+, taskset, perf, NumPy and Matplotlib. The runner discovers the existing sibling Google Benchmark build. BENCHMARK_DIR and PLOT_PYTHON select alternatives. A fresh run never replaces an earlier archive.',
          '从仓库根运行，确保 CPU 20 可用。依赖 GCC/C++20、CMake、Ninja、Catch2 3、Google Benchmark 1.9+、Python 3.12+、taskset、perf、NumPy、Matplotlib。运行器查找相邻已有 Google Benchmark 构建，BENCHMARK_DIR 和 PLOT_PYTHON 可指定其他依赖。新运行不会替换旧归档。'))
    add('''```bash
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --smoke
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --finish
```''')
    add(t('Recompute and package the existing run, without measuring again:','重新汇总并打包当前运行，无需重新测量。'))
    add(f'''```bash
bash benchmarks/size_class_allocator/v4/scripts/finish.sh build/benchmarks/v4/results/{run}
```''')
    add(t('From inside the extracted ZIP, verify the manifest and independently recompute CSV and plots. To rebuild measured versions, set FROZEN to the included source directory and use the same runner with an accessible benchmark package. The gzip latency arrays are little-endian unsigned 64-bit nanoseconds, split arrays contain allocation samples first.',
          '在解压后的 ZIP 根目录验证清单并独立复算 CSV 和图表。如需重建实测版本，设置 FROZEN 为归档的 source 目录并使用同一运行器及可用 Benchmark 包。gzip 延迟数组为小端无符号 64 位纳秒，分段数组前半为申请样本。'))
    add('''```bash
python3 -B -c 'import hashlib,json,pathlib; m=json.load(open("manifest.json"))["files"]; assert all(hashlib.sha256(pathlib.Path(k).read_bytes()).hexdigest()==v["sha256"] for k,v in m.items()); print(len(m))'
python3 -B benchmarks/size_class_allocator/v4/scripts/summarize.py .
MPLCONFIGDIR="$PWD/build/mpl" XDG_CACHE_HOME="$PWD/build/cache" python3 -B benchmarks/size_class_allocator/v4/scripts/plot.py .
FROZEN="$PWD/source" python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --finish
```''')
    add(t('The finalized single-thread allocator retains E1 KeepOld for its predictable one-page-per-class bound and small metadata. The larger retention limits and KeepNew remain experimental comparisons. This completes V1–V4; concurrency is a later research phase requiring a separate design.',
          '单线程正式实现确定保留 E1 KeepOld，获得可预测的每类一页保留上限和较小元数据。较大保留上限与 KeepNew 保留为实验对照。至此 V1–V4 开发结束，并发分配器属于后续单独设计的研究阶段。'))
    return '\n\n'.join(parts)+'\n'

for zh,name in [(False,'README.md'),(True,'README.zh-CN.md')]:
    (r/name).write_text(report(zh))
