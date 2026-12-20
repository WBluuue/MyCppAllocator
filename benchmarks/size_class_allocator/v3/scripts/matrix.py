"""Explicit contrasts. Each tuple of conditions is a matched comparison."""
from collections import namedtuple
Case=namedtuple('Case','study mode work n api order versions')
common=['Fixed64A8','Uniform','Random8','Skewed','MixedAlignment','MixedBypass']
def matrix():
    cases=[]
    def add(g,m,w,n,api='Direct',order='FIFO',versions='V2 V3'):
        cases.append(Case(g,m,w,n,api,order,versions))
    for api in ['Direct','PMR']:
        for w in common:
            add('B1','Interleaved',w,4096,api)
            ns=[256,1024,4096,16384] if w in [common[0],common[4]] else [1024 if w=='Skewed' else 4096]
            for n in ns:
                for m in ['Cold','Warm','Churn']:
                    if w!='MixedBypass' or m=='Churn':add('B1',m,w,n,api)
        for m,n in [('Stable',62),('Flip',63)]:add('B1',m,common[0],n,api)
    for w in (common[0],common[4]):
        for order in ('LIFO','Random'):
            for m in ['Warm','Cold']:add('B1',m,w,4096,'Direct',order)
    for m in ['Fresh','Fragmented','Churned']:
        for n in [256,1024,81920,655360]:
            for o in ['Creation','Random']:
                add('B2',m,'Node64',n,'Visit',o)
        for n in [512,40960]:
            for o in ['Creation','Random']:
                add('B2',m,'Node128',n,'Visit',o)
        for w in ['List','Map','Unordered']+(['Vector'] if m=='Fresh' else []):
            for n in [1024,65536]:
                add('B2',m,w,n,'Visit','Natural')
    for w in common:
        for n in [256,1024,4096,16384]:
            add('B3','Memory',w,n,'Direct','Half')
        if w in ['Fixed64A8','MixedAlignment','Skewed']:
            for o in ['LongLived','HighWater']:
                add('B3','Memory',w,16384,'Direct',o)
    for w in ['Fixed8A8','Fixed64A8','Fixed256A8','Fixed320A8','Fixed512A8','MixedAlignment']:
        for m in ['Cold','Warm','Churn']:
            add('B4',m,w,4096,'Direct','FIFO','V3 K4 K8')
        for n in [256,4096]:
            add('B4','Memory',w,n,'Direct','Half','V3 K4 K8')
    for w,n in [('Node64',81920),('Node320',16384)]:
        for m in ['Fresh','Fragmented']:
            add('B4',m,w,n,'Visit','Creation','V3 K4 K8')
    for w in ['Fixed64A8','Fixed512A8','MixedAlignment']:
        for m in ['Interleaved','Warm','Churn']:
            add('B5a',m,w,4096,'Direct','FIFO','V3 Unchecked')
    for w in ['Fixed64A8','Fixed320A8']:
        for m in ['Fragmented','Churn']:
            add('B5b',m,w,4096,'Direct','Random' if m=='Fragmented' else 'FIFO','V3 Head')
    add('B5b','Churn','MixedAlignment',4096,'Direct','FIFO','V3 Head')
    for m in ['Fragmented','Churned']:
        for o in ['Creation','Random']:
            add('B5b',m,'Node64',81920,'Visit',o,'V3 Head')
        add('B5b',m,'List',65536,'Visit','Natural','V3 Head')
    assert len(cases)==len(set(cases))
    return cases
def lat(c):
    if c.study!='B1' or c.order!='FIFO':return False
    if c.mode in ['Stable','Flip']:return c.api=='Direct'
    if c.n!=4096:return False
    if c.mode in ('Churn','Interleaved'):return c.work in ('Fixed64A8','MixedAlignment','MixedBypass')
    return c.api=='Direct' and c.work in ('Fixed64A8','MixedAlignment')
timer=Case('B1','Timer','Clock',0,'Direct','FIFO','V2 V3')
def trace(c):
    return c.api!='PMR' and c.study!='B5a'
def label(c):
    return '-'.join(str(x) for x in c[:-1])
