"""Plot only formal measurements, or redraw the published summary CSV."""
from pathlib import Path
import csv, sys
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
import numpy as np
from matplotlib.patches import Patch

base=Path(sys.argv[1])
source=base/'processed' if (base/'processed').is_dir() else base/'data'
dest=Path(sys.argv[2]) if len(sys.argv)>2 else base/'figures'
dest.mkdir(parents=True,exist_ok=True)
plt.rcParams.update({'font.family':'DejaVu Sans','font.size':10,'axes.spines.top':False,
 'axes.spines.right':False,'axes.spines.left':False,'axes.spines.bottom':False,
 'text.color':'#16324d','axes.labelcolor':'#355269','xtick.color':'#355269','ytick.color':'#355269',
 'xtick.major.size':0,'ytick.major.size':0})
colors={'V3':'#365b95','E0':'#d97a39','E1':'#009282','L1':'#7857a5','L2':'#b3679b','L4':'#63852c','L8':'#b39a32','KeepNew':'#cc6b34'}
main=['V3','E1']
pol=['V3','E0','E1','L1','L2','L4','L8']
replace=['E1','KeepNew']
table={}
for name in ['speed','memory','activity','latency','pmu']:
    with (source/(name+'.csv')).open() as f:
        table[name]=[x for x in csv.DictReader(f) if x['phase']=='formal']

def get(arm,group,mode,work,n,field='median',table_name='speed',api='Direct',order='FIFO',**more):
    filters=dict(arm=arm,group=group,mode=mode,work=work,n=str(n),api=api,order=order,**more)
    rows=[x for x in table[table_name] if all(x[k]==v for k,v in filters.items())]
    assert rows,(table_name,filters)
    values=[float(x[field]) if x[field]!='NA' else np.nan for x in rows]
    return float(np.median(values))

def layout(name,title,subtitle,columns=2,legend=main,foot='Formal medians · CPU 20 (E-core) · GCC 16.2.1'):
    fig,axs=plt.subplots(1,columns,figsize=(12.6,4.8),squeeze=False)
    fig.subplots_adjust(left=.075,right=.985,top=.72,bottom=.20,wspace=.31)
    fig.text(.028,.92,title,fontsize=17,weight='bold')
    fig.text(.028,.84,subtitle,fontsize=10.5,color='#52708a')
    fig.text(.028,.035,foot,fontsize=9,color='#52708a')
    if legend:
        fig.legend(handles=[Patch(color=colors[v],label=v) for v in legend],loc='upper right',bbox_to_anchor=(.99,.985),ncol=len(legend),frameon=False)
    for ax in axs[0]:
        ax.grid(axis='y',color='#dae4eb',linewidth=.7)
        ax.set_axisbelow(True)
    return fig,axs[0],dest/(name+'.png')

def done(fig,path):
    fig.savefig(path,dpi=160,facecolor='white')
    plt.close(fig)
    print(path)

def bars(ax,ticks,arms,fn,y,title,digits=1,log=False):
    x=np.arange(len(ticks));w=.76/len(arms)
    for i,v in enumerate(arms):
        values=fn(v)
        series=ax.bar(x+(i-(len(arms)-1)/2)*w,values,w*.93,color=colors[v])
        if digits is not None:ax.bar_label(series,fmt='%.'+str(digits)+'f',padding=3,fontsize=8.5)
    ax.set_xticks(x,ticks)
    ax.set_ylabel(y);ax.set_title(title,weight='bold',fontsize=11,pad=9)
    if log:ax.set_yscale('log')
    ax.margins(y=.23 if digits is not None else .06)

def lines(ax,ticks,arms,fn,y,title,log=False):
    x=np.arange(len(ticks))
    for v in arms:ax.plot(x,fn(v),color=colors[v],linewidth=1.8,marker='o',markersize=3.6,label=v,linestyle='--' if v=='L1' else '-')
    ax.set_xticks(x,ticks)
    ax.set_ylabel(y);ax.set_title(title,weight='bold',fontsize=11,pad=9)
    if log:ax.set_yscale('log')

def b1(v,m,w='MixedAlignment',n=4096,api='Direct',field='median',table_name='speed',**kw):
    return get(v,'B1',m,w,n,field,table_name,api=api,**kw)

f,(a,b),p=layout('allocation','B1   Allocation and return','MixedAlignment · N = 4,096 · thread CPU time per pair')
modes=['Interleaved','Warm','Cold','Churn']
for ax,api in [(a,'Direct'),(b,'PMR')]:
    bars(ax,modes,main,lambda v:[b1(v,m,api=api) for m in modes],'ns / pair',api,1)
done(f,p)

f,(a,b),p=layout('tails','B1   Per-operation tails','MixedAlignment · N = 4,096 · separate allocation / return intervals (wall ns)',foot='Five fresh processes per series · nearest-rank percentiles · no timer subtraction')
for ax,mode in [(a,'Warm'),(b,'Churn')]:
    bars(ax,['Alloc P99','Return P99','Alloc P99.9','Return P99.9'],main,
         lambda v:[b1(v,mode,field=k,table_name='latency',operation=op) for k,op in [('p99','allocate'),('p99','deallocate'),('p999','allocate'),('p999','deallocate')]],
         'ns / operation',mode,0,log=mode=='Warm')
done(f,p)

f,(a,b),p=layout('paths','B1   Controlled page paths','64 B class · no growth (left) · isolated last return and following extra allocation (right)')
bars(a,['Non-empty','Retained'],main,lambda v:[b1(v,m,'Fixed64A8',n) for m,n in [('NonEmpty',2),('Retained',1)]],'CPU ns / pair','Replacement pairs',2)
bars(b,['Last return','Next growth'],main,lambda v:[b1(v,m,'Fixed64A8',126) for m in ('Reclaim','Growth')],'wall ns / event','Two-page fixture',1)
done(f,p)

f,axes,p=layout('lifecycle','B2   Outstanding bytes through the lifecycle','MixedAlignment · initial N = 16,384 · same survivors as V3 · idle snapshot follows drawdown',3,foot='Three independent tracking replays per cell · upstream bytes, not RSS')
stages=['initial','peak','drawdown','idle','regrowth','drain','release']
for ax,order,title in zip(axes,['HighWater','LongLived','RandomHalf'],['512 prefix survivors','512 spaced survivors','8,192 random survivors']):
    lines(ax,['Init','Peak','Down','Idle','Grow','Drain','Release'],main,lambda v:[get(v,'B2','Memory','MixedAlignment',16384,'current','memory',order=order,stage=s)/1024**2 for s in stages],'MiB upstream',title)
    ax.tick_params(axis='x',labelrotation=30)
done(f,p)

f,(a,b),p=layout('composition','B2   Where retained bytes go','MixedAlignment · drawdown from 16,384 to 512 live requests · entire upstream page account',legend=[],foot='Tracking replay · live + rounding + locked idle + empty idle + header + tail = upstream bytes')
parts=[('Requested','#365b95','requested'),('Round-up','#dfa447','rounding'),('Locked idle','#cc6b34','locked'),('Empty idle','#a5cfc3','idle'),('Header','#7857a5','header'),('Tail','#a8b4bd','tail')]
for ax,order in [(a,'HighWater'),(b,'LongLived')]:
    bottom=np.zeros(2)
    for label,color,k in parts:
        vals=np.array([get(v,'B2','Memory','MixedAlignment',16384,k,'memory',order=order,stage='drawdown') for v in main])/1024**2
        if k=='idle':vals-=np.array([get(v,'B2','Memory','MixedAlignment',16384,'locked','memory',order=order,stage='drawdown') for v in main])/1024**2
        ax.bar(main,vals,.63,bottom=bottom,color=color,label=label);bottom+=vals
    ax.set_ylabel('MiB upstream');ax.set_title(order,weight='bold');ax.set_ylim(0,5.6)
    ax.legend(loc='upper center',ncol=3,frameon=False,fontsize=8.5)
done(f,p)

f,(a,b),p=layout('retention_speed','B3   Repeated batches across capacity limits','FIFO · all blocks returned between rounds · memory remains owned according to policy',legend=pol)
for ax,w,cap in [(a,'Fixed64A8',63),(b,'Fixed320A8',25)]:
    ns=sorted([cap,cap+1,2*cap,4*cap,8*cap,8*cap+1,16*cap])
    lines(ax,[str(n) for n in ns],pol,lambda v:[get(v,'B3','Repeated',w,n) for n in ns],'CPU ns / pair',w,log=True)
    ax.set_xlabel('Requests per round')
done(f,p)

f,(a,b),p=layout('retention_space','B3   Retention capacity and repeated upstream growth','Fixed64A8 · 4 KiB pages · 63 blocks/page · four observed batches after warm-up',legend=pol,foot='Independent tracking replay · growth count per round and drained storage')
ns=sorted([63,64,126,252,504,505,1008])
lines(a,[str(n) for n in ns],pol,lambda v:[get(v,'B3','Repeated','Fixed64A8',n,'page_allocs','activity') for n in ns],'Upstream page allocations / batch','Repeated growth')
lines(b,[str(n) for n in ns],pol,lambda v:[get(v,'B3','Repeated','Fixed64A8',n,'current','memory',stage='drain')/1024 for n in ns],'KiB upstream after drain','Retained capacity')
for ax in (a,b):ax.set_xlabel('Requests per round')
done(f,p)

f,(a,b),p=layout('representation','B3   One pointer versus one list entry','E1 and L1 · KeepOld · same retention limit and request order',legend=['E1','L1'])
bars(a,['Interleaved','1 page','2 pages','16 pages'],['E1','L1'],
     lambda v:[get(v,'B3','Interleaved','Fixed64A8',4096)]+[get(v,'B3','Repeated','Fixed64A8',n) for n in (63,126,1008)],
     'CPU ns / pair','Fixed64A8',1)
bars(b,['PagePool','Allocator'],['E1','L1'],lambda v:[get(v,'B3','Repeated','Fixed64A8',63,k,'memory',stage='drain') for k in ('pool_size','alloc_size')],'bytes','Object size',0)
done(f,p)

f,(a,b),p=layout('replacement','B4   Empty-page replacement costs','Fixed320A8 · two full pages · 25 blocks/page · one actual upstream return',legend=replace)
bars(a,['Immediate','Between'],replace,lambda v:[get(v,'B4','Replace','Fixed320A8',50,order=o) for o in ('Immediate','Between')],'wall ns / last return','Complete replacement',1)
bars(b,['Immediate','Between'],replace,lambda v:[get(v,'B4','UpstreamFree','Fixed320A8',50,'p50','latency',order=o,operation='event') for o in ('Immediate','Between')],'wall ns / upstream return','Nested upstream call P50',0)
done(f,p)

f,(a,b),p=layout('reuse','B4   Reuse and first user writes','Fixed320A8 · 25 retained blocks · 256 KiB line-sweep interference',legend=replace)
for ax,m,title in [(a,'Reuse','Allocate retained blocks'),(b,'Access','First payload writes and checksum')]:
    bars(ax,['Immediate','Between','After'],replace,lambda v:[get(v,'B4',m,'Fixed320A8',50,order=o) for o in ('Immediate','Between','After')],'wall ns / block',title,2)
done(f,p)

f,(a,b),p=layout('reuse_pmu','B4   Reuse locality counters','Fixed320A8 · PMU pass independent of clock measurements · per 1,000 blocks',legend=replace,foot='User-mode PMU groups · NA is missing · completed walks are a subset of DTLB misses')
for ax,event,title in [(a,'l1_miss','Retired L1-miss load uops'),(b,'walk','Completed DTLB page walks')]:
    bars(ax,['Immediate','Between','After'],replace,lambda v:[1000*get(v,'B4','Reuse','Fixed320A8',50,'median','pmu',order=o,event=event) for o in ('Immediate','Between','After')],'events / 1,000 blocks',title,1)
done(f,p)


f,(a,b),p=layout('mixed_retention','B3   Mixed-class retention and nonlinear growth cost','MixedAlignment · Warm N = 4,096 · separate speed and tracking passes',legend=[])
arms=pol
for ax,metric,title,unit in [(a,'minor_round','Minor faults per timed batch','minor faults / batch'),(b,'median','Allocation and return time','CPU ns / pair')]:
    vals=[get(v,'B3','Warm','MixedAlignment',4096,metric) for v in arms]
    series=ax.bar(arms,vals,color=[colors[v] for v in arms],width=.68)
    ax.bar_label(series,fmt='%.1f',padding=3,fontsize=9)
    ax.set_ylabel(unit);ax.set_title(title,weight='bold',fontsize=11)
    ax.margins(y=.2)
done(f,p)
