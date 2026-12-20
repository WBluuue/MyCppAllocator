"""Draw from a run's processed/ or the published data/. No raw or timing files modified."""
import csv,sys
from pathlib import Path
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
import numpy as np
from matplotlib.patches import Patch

base=Path(sys.argv[1])
source=base/'processed' if (base/'processed').is_dir() else base/'data'
dest=Path(sys.argv[2]) if len(sys.argv)>2 else base/'figures'
dest.mkdir(parents=True,exist_ok=True)
plt.rcParams.update({'font.family':'DejaVu Sans','font.size':10.5,'axes.spines.top':False,
    'axes.spines.right':False,'axes.spines.left':False,'axes.spines.bottom':False,
    'text.color':'#142d43','axes.labelcolor':'#284359','ytick.color':'#354f65',
    'xtick.color':'#354f65','xtick.major.size':0,'ytick.major.size':0})
pal={'V2':'#365895','V3':'#00927e','K4':'#c4632b','K8':'#7653a8','Unchecked':'#c4632b','Head':'#7653a8'}
arms=['V2','V3']
table={}
for kind in ['speed','memory','latency','locality']:
    with (source/(kind+'.csv')).open() as f:
        table[kind]=[x for x in csv.DictReader(f) if x['phase']=='formal']
def get(arm,study,mode,work,n,k='median',t='speed',**kwargs):
    filters=dict(arm=arm,study=study,mode=mode,work=work,n=str(n),**kwargs)
    rows=[r for r in table[t] if all(r[j]==v for j,v in filters.items())]
    assert len(rows)==1,(filters,len(rows))
    val=rows[0][k]
    return np.nan if val=='NA' else float(val)
def pair(v,m,w='MixedAlignment',n=4096,k='median',study='B1',api='Direct',order='FIFO',t='speed'):
    return get(v,study,m,w,n,k,t,api=api,order=order)
def node(v,o,n=81920,k='median',m='Fragmented',t='speed',**kwargs):
    return get(v,'B2',m,'Node64',n,k,t,order=o,**kwargs)
def mem(v,k,n=16384,s='partial',o='Half',study='B3'):
    return get(v,study,'Memory','MixedAlignment',n,k,'memory',order=o,stage=s)
def panel(name,title,sub,n=2,legend=arms,notes='Median of five processes'):
    global fig,filename
    filename=dest/(name+'.png')
    fig,axes=plt.subplots(1,n,figsize=(12.6,4.8),squeeze=False)
    fig.subplots_adjust(left=.073,bottom=.19,top=.727,right=.978,wspace=.32)
    fig.text(.027,.91,title,size=17,weight='bold')
    fig.text(.027,.84,sub,size=11,color='#466174')
    fig.text(.027,.035,notes+'    /    Formal matrix   •   i9-14900HX   •   CPU 20 (E-core)   •   GCC 16.2.1',size=9,color='#506982')
    if legend:
        fig.legend(handles=[Patch(color=pal[v],label=v) for v in legend],loc='upper right',
                   bbox_to_anchor=(.986,.985),ncol=len(legend),frameon=False,handlelength=1.25)
    for ax in axes[0]:
        ax.grid(axis='y',color='#dbe4ed',linewidth=.8)
        ax.set_axisbelow(True)
    return axes[0]
def save():
    fig.savefig(filename,dpi=158,facecolor='white')
    plt.close(fig)
    print(filename)
def bars(ax,labels,func,y,title,versions=arms,decimals=None):
    x=np.arange(len(labels))
    width=.77/len(versions)
    for i,v in enumerate(versions):
        a=func(v)
        b=ax.bar(x+(i-(len(versions)-1)/2)*width,a,width*.93,color=pal[v])
        if decimals is not None:ax.bar_label(b,fmt='%.'+str(decimals)+'f',padding=3,fontsize=9)
    ax.set_xticks(x,labels)
    ax.set_ylabel(y)
    ax.set_title(title,fontsize=11.5,weight='bold',pad=9)
    ax.margins(y=.22 if decimals is not None else .07)
def stack(ax,labels,series,y,title,colors):
    bottom=np.zeros(len(labels))
    for color,(name,values) in zip(colors,series.items()):
        ax.bar(np.arange(len(labels)),values,.69,bottom=bottom,color=color,label=name)
        bottom+=values
    ax.set_xticks(np.arange(len(labels)),labels)
    ax.set_ylabel(y)
    ax.set_title(title,fontsize=11.5,weight='bold',pad=9)
    ax.legend(loc='upper center',ncol=3,frameon=False,fontsize=9)
    ax.set_ylim(0,max(bottom)*1.33)
a,b=panel('allocation','B1    Allocation and return','MixedAlignment   /   N = 4,096   /   FIFO batches   /   CPU time per pair')
for ax,api in zip((a,b),['Direct','PMR']):
    modes=['Interleaved','Warm','Churn','Cold']
    bars(ax,modes,lambda v:[pair(v,m,api=api) for m in modes],'ns / pair',api,decimals=1)
save()
a,b=panel('transition','B1    Toggling the full state','Fixed64A8   /   Direct   /   62 or 63 live blocks   /   same last-slot replacement   /   no growth')
for ax,key,unit in [(a,'median','ns / pair'),(b,'instructions','instructions / pair')]:
    bars(ax,['Stable · 62','Flip · 63'],lambda v:[pair(v,m,'Fixed64A8',n,key) for m,n in [('Stable',62),('Flip',63)]],
         unit,'Thread CPU time' if ax==a else 'User-mode instructions',decimals=2 if ax==a else 0)
save()
a,b=panel('latency','B1    Replacement latency','Direct Churn   /   N = 4,096   /   monotonic clock   /   timer overhead included',notes='500,000 raw pairs per series • nearest rank • no subtraction')
for ax,w in zip((a,b),['MixedAlignment','MixedBypass']):
    bars(ax,['P50','P95','P99','P99.9'],lambda v:[pair(v,'Churn',w,4096,k,t='latency') for k in ['p50','p95','p99','p999']],
         'ns / pair',w,decimals=0)
save()
a,b=panel('traversal','B2    Linked node traversal','Fragmented   /   64 B nodes   /   payload size on x-axis   /   dependent loads after warm-up')
orders=['Creation','Random']
for ax,o in zip((a,b),orders):
    bars(ax,['16 KiB','64 KiB','5 MiB','40 MiB'],lambda v:[node(v,o,n) for n in [256,1024,81920,655360]],
         'ns / node',o+' order',decimals=1)
save()
a,b=panel('containers','B2    PMR traversal','65,536 elements   /   natural iteration order   /   construction and allocation excluded')
for ax,m in zip((a,b),['Fresh','Fragmented']):
    ww=['List','Map','Unordered']+(['Vector'] if m=='Fresh' else [])
    bars(ax,ww,lambda v:[get(v,'B2',m,w,65536) for w in ww],'ns / element',m,decimals=2)
save()
axes=panel('misses','B2    Retired load misses and completed walks','Fragmented Node64   /   40 MiB   /   traversal-only PMU passes   /   user mode',3)
for ax,(k,title) in zip(axes,[('l1_miss','Retired L1 misses'),('l3_miss','Retired L3 misses'),('walk','Completed DTLB walks')]):
    bars(ax,orders,lambda v:[1000*node(v,o,655360,k) for o in orders],'events / 1,000 nodes',title,decimals=0)
save()
a,b=panel('address','B2    Address locality','Fragmented Node64   /   5 MiB   /   non-overlapping windows of 64 visits   /   OS page = 4 KiB',notes='Single independent tracking replay per series')
for ax,k,title in [(a,'os64','Distinct OS pages'),(b,'units64','Distinct chunks (V2) or pages (V3)')]:
    bars(ax,orders,lambda v:[node(v,o,k=k,t='locality',stage='visit') for o in orders],'mean count / window',title,decimals=2)
save()
a,b=panel('footprint','B3    Static and upstream storage','MixedAlignment   /   initial allocation   /   static objects shown separately from upstream bytes')
bars(a,['Pool','Allocator','PMR adapter'],lambda v:[mem(v,k) for k in ['pool_size','alloc_size','pmr_size']],
     'bytes','Static object size',decimals=0)
ns=[256,1024,4096,16384]
bars(b,[f'{i:,}' for i in ns],lambda v:[100*mem(v,'util',n,'initial') for n in ns],'% of upstream bytes','Utilization by live count',decimals=1)
save()
a,b=panel('composition','B3    Upstream byte decomposition','MixedAlignment   /   initial   /   N = 16,384   /   different scales for the full account and overhead',legend=[])
colors=['#44668f','#d88b36','#72b8ab','#9460a7','#bf5555']
parts={'Payload':'requested','Rounding':'rounding','Idle':'idle','Header':'header','Tail':'tail'}
for i,ax in enumerate((a,b)):
    stack(ax,arms,{l:[mem(v,k,s='initial')/1024 for v in arms] for l,k in list(parts.items())[i:]},'KiB',
          ['All upstream storage','Excluding requested bytes'][i],colors[i:])
save()
a,b=panel('occupancy','B3    Empty pages after a drawdown','MixedAlignment   /   high-water N = 16,384   /   partial stage   /   no upstream reclamation in V3',legend=[])
pol=['Half','LongLived','HighWater']
ticks=['Half','Long-lived','High water']
stack(a,ticks,{k:[mem('V3',s,o=o) for o in pol] for k,s in zip(['Empty','≤25%','≤50%','≤75%','<100%','Full'],
      ['empty','partial0','partial1','partial2','partial3','full'])},'V3 pages','Occupancy bins (upper limits)',
      ['#cdd9e4','#8ccdc1','#45ad9b','#238b7b','#345d87','#173d5e'])
bars(b,ticks,lambda v:[100*mem(v,'empty_fraction',o=o) for o in pol],'% of pooled upstream bytes','Whole empty chunks or pages',decimals=1)
b.legend(handles=[Patch(color=pal[v],label=v) for v in arms],loc='upper left',frameon=False)
save()
policy=['K4','V3','K8']
a,b=panel('policy','B4    Page size and working set','MixedAlignment   /   K4 = 4 KiB   /   V3 = grouped   /   K8 = 8 KiB',legend=policy)
bars(a,['Warm','Churn'],lambda v:[pair(v,m,study='B4') for m in ['Warm','Churn']],'ns / pair','Direct · N = 4,096',policy,1)
bars(b,['256','4,096'],lambda v:[100*mem(v,'util',n,'initial',study='B4') for n in [256,4096]],'% of upstream bytes','Initial utilization by live count',policy,1)
save()
a,b=panel('ablation','B5    Mechanism controls','Direct   /   N = 4,096   /   V3 retains the guard and reopens full pages at the tail',legend=[])
for ax,vv,ww,g,title in [(a,'Unchecked',['Fixed64A8','Fixed512A8','MixedAlignment'],'B5a','Bump guard · warm batches'),
                        (b,'Head',['Fixed64A8','Fixed320A8','MixedAlignment'],'B5b','Reopening policy · churn')]:
    bars(ax,[x.replace('Fixed','') for x in ww],lambda v:[pair(v,'Warm' if ax==a else 'Churn',w,study=g) for w in ww],
         'ns / pair',title,['V3',vv],2)
    ax.set_ylim(0,ax.get_ylim()[1]*1.15)
    ax.legend(handles=[Patch(color=pal[v],label=v) for v in ['V3',vv]],ncol=2,loc='upper center',frameon=False)
save()
