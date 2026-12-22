"""Matched contrasts; every cell names its binary, operation and window."""
from collections import namedtuple
Case=namedtuple('Case','group mode work n api order arms')
baseline='V3 E1'
policies='V3 E0 E1 L1 L2 L4 L8'
replacement='E1 KeepNew'
# Header is 64 B on the verified x86-64 layout; the C++ validation also checks geometry.
cap={'Fixed64A8':63,'Fixed320A8':25}
common=['Fixed64A8','Fixed320A8','Uniform','Random8','Skewed','MixedAlignment']

def matrix():
    cases=[]
    def add(g,m,w,n,api='Direct',order='FIFO',arms=baseline):
        cases.append(Case(g,m,w,n,api,order,arms))
    for w in common:
        add('B1','Interleaved',w,4096)
        for n in ([256,4096] if w in ('Fixed64A8','Fixed320A8','MixedAlignment') else [1024]):
            for m in ('Cold','Warm','Churn'):add('B1',m,w,n)
    for w in ('Fixed64A8','MixedAlignment'):
        for m in ('Cold','Warm','Churn'):add('B1',m,w,16384)
    for w in ('Fixed64A8','MixedAlignment'):
        add('B1','Interleaved',w,4096,'PMR')
        for m in ('Cold','Warm','Churn'):add('B1',m,w,4096,'PMR')
    for w in cap:
        add('B1','NonEmpty',w,2)
        add('B1','Retained',w,1)
        for m in ('Reclaim','Growth'):add('B1',m,w,2*cap[w])
        add('B1','Cycle',w,cap[w]+1)
    # B2 lifecycle cases follow the V3 survivor selection.
    for w,n in [('Fixed64A8',4096),('Fixed320A8',4096),('Skewed',16384),('MixedAlignment',4096),('MixedAlignment',16384)]:
        for order in ('HighWater','LongLived','RandomHalf','Drain'):
            add('B2','Memory',w,n,order=order)
            if order!='Drain' and (w=='MixedAlignment' or order=='HighWater'):
                add('B2','Regrow',w,n,order=order)
    for m in ('Interleaved','Warm','Churn'):add('B2',m,'MixedAlignment',4096)
    for w,npage in cap.items():
        for k in (1,2,4,8,16):
            add('B3','Repeated',w,npage*k,arms=policies)
        for k in (npage+1,8*npage+1):
            add('B3','Repeated',w,k,arms=policies)
    add('B3','Interleaved','Fixed64A8',4096,arms=policies)
    for n in (256,4096):add('B3','Warm','MixedAlignment',n,arms=policies)
    for w in ('Fixed64A8','MixedAlignment'):add('B3','Churn',w,4096,arms=policies)
    add('B3','Regrow','MixedAlignment',4096,order='HighWater',arms=policies)
    add('B3','Memory','MixedAlignment',4096,order='HighWater',arms=policies)
    for w,npage in cap.items():
        for order in ('Immediate','Between','After'):
            for m in ('Reuse','Access'):add('B4',m,w,2*npage,order=order,arms=replacement)
            if order!='After':
                add('B4','Replace',w,2*npage,order=order,arms=replacement)
                add('B4','UpstreamFree',w,2*npage,order=order,arms=replacement)
        add('B4','Cycle',w,npage+1,arms=replacement)
    assert len(set(cases))==len(cases)
    return cases

def label(c):
    return '-'.join(str(x) for x in c[:-1])
def kinds(c):
    result=['trace']
    if c.mode=='Memory' or c.group=='B2' and c.mode!='Regrow':return result
    if c.mode!='UpstreamFree':result.extend(['speed','pmu'])
    if c.group=='B4':result.append('latency')
    elif c.group=='B1' and c.api=='Direct':
        if c.mode in ('NonEmpty','Retained','Reclaim','Growth','Cycle') or c.work in ('Fixed64A8','MixedAlignment') and c.n==4096:
            result.append('latency')
    elif c.group=='B3':
        if c.mode=='Repeated' and c.n in (cap[c.work]+1,16*cap[c.work]) or c.mode in ('Warm','Churn') and c.work=='MixedAlignment' and c.n==4096:
            result.append('latency')
    return result
timer=Case('Control','Timer','Clock',1,'Direct','FIFO','V3 E1')

def is_event(c):
    return c.mode in ('Reclaim','Growth','Regrow','Replace','Reuse','Access','UpstreamFree')

def reps(c,kind):
    if kind=='trace':return 3 if c.mode=='Memory' else 1
    if kind=='pmu':return 3
    return 5

def argument(c,kind,smoke=False):
    if smoke:
        return {'trace':0,'speed':1,'pmu':1,'latency':8}[kind]
    if kind=='trace':return 0
    if is_event(c):
        if c.mode=='Regrow':return {'speed':48,'pmu':16}[kind]
        return {'speed':2048,'pmu':512,'latency':8192}[kind]
    return {'speed':100000000,'pmu':131072,'latency':32768}[kind]

def plan():
    rows=[]
    for c in matrix()+[timer]:
        for k in (['latency'] if c==timer else kinds(c)):
            for v in c.arms.split():
                rows.append(dict(id=label(c),kind=k,arm=v,reps=reps(c,k),argument=argument(c,k),
                                 clock='monotonic' if k=='latency' or is_event(c) else 'thread_cpu' if k=='speed' else 'NA',
                                 unit='snapshot' if k=='trace' else 'event' if k=='latency' else
                                      'alloc' if c.mode in ('Regrow','Reuse','Growth') else 'block' if c.mode=='Access' else
                                      'return' if c.mode in ('Reclaim','Replace','UpstreamFree') else 'pair',
                                 **c._asdict()))
    assert len({(x['kind'],x['id'],x['arm']) for x in rows})==len(rows)
    return rows
