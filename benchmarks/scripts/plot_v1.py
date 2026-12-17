"""Generate matched-panel figures. Read only measured rows and raw latency samples."""
from pathlib import Path
import csv,gzip,sys
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
import numpy as np
from collections import defaultdict
r=Path(sys.argv[1])
out=r/'figures'
out.mkdir(exist_ok=True)
def read(name):
    f=r/'processed'/(name+'.csv')
    if not f.exists():return []
    with f.open() as src:return list(csv.DictReader(src))
colors=dict(Direct='#126597',PMR='#16a396',StdPool='#e49934',NewDelete='#a65170',FixedPool='#67758e',
            Slots='#da7953',Hybrid='#126597',FixedBytes='#20a486',FixedCount='#b45667',Array='#126597',
            OptionalLazy='#db842b',UniquePtrLazy='#7758ab',Clock='#646c76')
plt.rcParams.update({'font.size':9,'axes.spines.right':False,'axes.spines.top':False,'axes.titlelocation':'left',
 'axes.titleweight':'bold','axes.labelcolor':'#30485b','text.color':'#193650','figure.facecolor':'#fafbfc','axes.axisbelow':True})
arms=['Direct','PMR','StdPool','NewDelete']
pol=['Hybrid','FixedBytes','FixedCount']
meta=['Array','OptionalLazy','UniquePtrLazy']
rows=read('benchmark_summary')
v={x['benchmark_name']:float(x['ns_median']) for x in rows}
def available(g):return any(x['group']==g for x in rows)
def panel(title,n=2):
    global fig,ax
    fig,axes=plt.subplots(n//2,2,figsize=(13,4.2*(n//2)+.7),layout='constrained',squeeze=False)
    ax=axes.flatten()
    fig.suptitle(title,fontsize=15,fontweight='bold')
def finish(name):
    for a in ax:
        a.grid(axis='y',alpha=.24)
        a.legend(fontsize=8,framealpha=.8)
    fig.savefig(out/(name+'.png'),dpi=160)
    plt.close(fig)
def bars(a,title,labels,series,y='CPU ns / pair',log=False):
    x=np.arange(len(labels))
    width=.82/len(series)
    for j,(k,data) in enumerate(series.items()):
        a.bar(x+width*(j-(len(series)-1)/2),data,width*.94,label=k,color=colors.get(k))
    a.set_xticks(x,labels,rotation=18 if len(labels)>3 else 0,ha='center')
    a.set(title=title,ylabel=y)
    if log:a.set_yscale('log')
def compare(a,title,labels,keys,alloc=arms,y='CPU ns / pair',log=False):
    bars(a,title,labels,{k:[v[t.format(k)] for t in keys] for k in alloc},y,log)
if available('B1'):
    panel('B1   |   Pair throughput across allocation patterns · median of run means',4)
    fixed=['8/8','24/8','64/8','64/64','256/16','512/64']
    compare(ax[0],'Immediate reuse · bytes / alignment',fixed,['B1/{}/Interleaved/Fixed'+w.replace('/','A')+'/4096' for w in fixed])
    labels=['Uniform','ShuffledUniform','Random','Mixed']
    compare(ax[1],'Immediate reuse · trace order',labels,['B1/{}/Interleaved/'+w+'/4096' for w in labels])
    compare(ax[2],'Batch of 4096 · fresh vs primed',['64 cold','64 warm','Random cold','Random warm'],
            ['B1/{}/'+m+'/'+w+'/4096' for w in ['Fixed64A8','Random'] for m in ['Cold','Batch']])
    compare(ax[3],'Mixed · FIFO vs steady churn',['FIFO 256','FIFO 4096','Churn 256','Churn 4096'],
            ['B1/{}/'+m+'/Mixed/'+n for m in ['Batch','Churn'] for n in ['256','4096']])
    finish('B1_pairs')
if available('B2'):
    panel('B2   |   Unpooled lookup · 4096 bytes / 16 alignment')
    for i,arm in enumerate(['Direct','Slots']):
        a=ax[i]
        ns=[1,4,16,64,256,1024]
        for m in ['First','Middle','Last','Random']:
            a.plot(ns,[v[f'B2/{arm}/{m}/Lookup4096A16/{n}'] for n in ns],marker='o',label=m)
        a.set_xscale('log',base=2);a.set_xticks(ns,list(map(str,ns)))
        a.set(title=['Full release · new/delete upstream','Mechanism control · preallocated slots'][i],ylabel='Wall ns / deallocation, including clock',xlabel='Live records before removal')
    top=max(a.get_ylim()[1] for a in ax)
    for a in ax:a.set_ylim(0,top)
    finish('B2_lookup')
if available('B3'):
    panel('B3   |   64-byte block · single allocation including timer overhead')
    for i,spec in enumerate([[('First',1),('Bump',2),('Reuse',0)],[('Growth',65),('Growth',129),('Growth',193),('Metadata',257),('Metadata',513)]]):
        compare(ax[i],['Initial and prepared paths','Growth · *descriptor capacity change'][i],
          [m if i==0 else str(n)+('*' if m=='Metadata' else '') for m,n in spec],
          ['B3/{}/'+m+'/Fixed64A8/'+str(n) for m,n in spec],['Direct','FixedPool'],'Wall ns / allocation')
    finish('B3_growth')
if available('B4'):
    panel('B4   |   Pool metadata · construction, footprint and reuse',4)
    compare(ax[0],'Empty object · clock included',['Construct','Destroy'],['B4/{}/'+m+'/Classes/0' for m in ['Construct','Destroy']],meta,'Wall ns / event')
    counts=[1,8,16,32,64]
    for k in meta:
        ax[1].plot(counts,[v[f'B4/{k}/Activate/Classes/{n}'] for n in counts],marker='o',label=k,color=colors[k])
        data=[x for x in read('metadata') if x['allocator']==k]
        ax[2].plot([int(x['active']) for x in data],[(int(x['static_bytes'])+int(x['dynamic_pool_bytes']))/1024 for x in data],marker='.',label=k,color=colors[k])
    ax[1].set(title='First use · includes initial chunks',xlabel='Classes activated',ylabel='Wall ns / activation batch')
    ax[2].set(title='Object + known pool payload only',xlabel='Classes activated',ylabel='KiB, excluding chunks')
    compare(ax[3],'Random · N = 4096',['Interleaved','Batch','Churn'],['B4/{}/'+m+'/Random/4096' for m in ['Interleaved','Batch','Churn']],meta)
    finish('B4_metadata')
if available('B5'):
    panel('B5   |   Chunk policy · matched throughput and retention',4)
    sizes=[8,64,256,512]
    fixed=['Fixed8A8','Fixed64A8','Fixed256A16','Fixed512A64']
    bars(ax[0],'Capacity by block size (bytes)',sizes,{'Hybrid':[max(16,4096//b) for b in sizes],'FixedBytes':[4096//b for b in sizes],'FixedCount':[64]*4},'Blocks / chunk')
    bars(ax[1],'Warm batch of 4096 · block bytes',sizes,{k:[1000/v[f'B5/{k}/Batch/{w}/4096'] for w in fixed] for k in pol},'Million pairs / CPU second')
    trade=read('time_space')
    if trade:
        for k in pol:
            sub=[x for x in trade if x['allocator']==k and x['workload']=='Fixed512A64' and x['mode']=='Cold']
            for a,f,scale in [(ax[2],'retained',1024),(ax[3],'cpu_ns_pair',1)]:
                a.plot([int(x['n']) for x in sub],[float(x[f])/scale for x in sub],label=k,color=colors[k],marker='o')
        for a in ax[2:]:a.set_xscale('log',base=2)
        ax[2].set(title='512 B · retention before release',xlabel='Batch size',ylabel='KiB outstanding',yscale='log')
        ax[3].set(title='512 B · fresh allocator',xlabel='Batch size',ylabel='CPU ns / pair')
    else:
        for a,w in zip(ax[2:],['Fixed8A8','Fixed512A64']):
            compare(a,w+' cold',[16,64,256,4096],['B5/{}/Cold/'+w+'/'+str(n) for n in [16,64,256,4096]],pol)
    finish('B5_policy')
if available('B6'):
    panel('B6   |   PMR containers · end-to-end CPU time',4)
    for i,(kind,modes) in enumerate([('Vector',['Push','Reserve','Sized','Reuse']),('List',['Clear','Build','Churn']),('Map',['Build','Reserve','Churn']),('String',[]) ]):
        keys=['B6/{}/'+m+'/'+kind+'/1024' for m in modes] if modes else ['B6/{}/Assign/String/'+str(n) for n in [8,32,1024]]+['B6/{}/Append/String/1024']
        compare(ax[i],kind+(' · 1024 elements' if modes else ' · length in bytes'),modes or ['8','32','1024','Append 1024'],keys,arms[1:],'CPU ns / workload',True)
    finish('B6_containers')
if (r/'raw/memory.csv').exists():
    panel('B7   |   Memory accounting · upstream allocations only, not RSS',4)
    data=read('memory_summary')
    labels=['Uniform','Random','Mixed']
    def batch(k,w):return next(x for x in data if x['allocator']==k and x['mode']=='Batch' and x['n']=='4096' and x['workload']==w)
    bars(ax[0],'Internal fragmentation · full batch of 4096',labels,{'Direct':[float(batch('Direct',w)['fragmentation_rate'])*100 for w in labels]},'% of mapped live bytes')
    bars(ax[1],'Requested / outstanding · full batch of 4096',labels,{k:[float(batch(k,w)['utilization'])*100 for w in labels] for k in arms},'%')
    with (r/'raw/memory.csv').open() as f:raw=list(csv.DictReader(f))
    for k in arms:
        ts=[x for x in raw if x['allocator']==k and x['n']=='4096' and x['workload']=='Mixed']
        for a,m in [(ax[2],'Batch'),(ax[3],'Churn')]:
            pts=[x for x in ts if x['mode']==m and (m=='Batch' or x['phase']=='churn')]
            a.plot([x['phase'] if m=='Batch' else int(x['step']) for x in pts],[int(x['outstanding'])/1048576 for x in pts],marker='.' if m=='Batch' else None,label=k,color=colors[k])
    ax[2].set(title='Mixed · 4096 objects',ylabel='Outstanding MiB')
    ax[3].set(title='Mixed · 4096 live objects',ylabel='Outstanding MiB',xlabel='Replacement steps')
    finish('B7_memory')
if (r/'raw/latency.csv.gz').exists():
    panel('B8   |   Single operations · raw steady clock, no subtraction',4)
    d=defaultdict(list)
    with gzip.open(r/'raw/latency.csv.gz','rt') as f:
        next(f)
        for line in f:
            k,w,op,i,x=line.split(',')
            if w in ['MixedChurn','Empty']:d[k].append(int(x))
    for k,vals in d.items():
        xx,c=np.unique(vals,return_counts=True)
        a=ax[0];a.step(xx,(len(vals)-np.cumsum(c))/len(vals),where='post',label=k,color=colors[k])
        bins=np.geomspace(1,max(vals)+1,60)
        ax[1].hist(vals,bins=bins,histtype='step',label=k,color=colors[k])
    ax[0].set(title='Mixed churn vs empty timer · CCDF',xscale='log',yscale='log',xlabel='Wall ns',ylabel='P(T > x)')
    ax[1].set(title='Mixed churn vs empty timer · log bins',xscale='log',yscale='log',xlabel='Wall ns',ylabel='Samples per bin')
    ax[2].plot(d['Direct'][:1000],lw=.8,color=colors['Direct'],label='Direct')
    ax[2].set(title='Mixed churn · first 1000 consecutive pairs',xlabel='Sample index',ylabel='Wall ns')
    l=read('latency_summary')
    bars(ax[3],'Direct · per-allocation growth percentiles',['P50','P95','P99','P99.9'],{w:[int(next(x for x in l if x['path']==w and x['allocator']=='Direct')[p]) for p in ['p50','p95','p99','p999']] for w in ['Growth1','Growth65','Growth257','Growth513']},'Wall ns, log scale',True)
    finish('B8_latency')

if read('isolated_B4') and available('B4'):
    panel('Sensitivity   |   Activation and conditional tails')
    isolated={d['arm']:float(d['median_ns']) for d in read('isolated_B4')}
    bars(ax[0],'64 classes · same code, different process history',['Within B4','Separate process'],
         {a:[v[f'B4/{a}/Activate/Classes/64']/1000,isolated[a]/1000] for a in meta},'Wall µs / activation batch')
    lat=read('latency_summary')
    bars(ax[1],'Mixed churn · 4096 live allocations',['P50','P95','P99','P99.9'],
         {k:[int(next(x for x in lat if x['path']=='MixedChurn' and x['allocator']==k)[p]) for p in ['p50','p95','p99','p999']] for k in arms},'Wall ns / replacement')
    finish('sensitivity')
