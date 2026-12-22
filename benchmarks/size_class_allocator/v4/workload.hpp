#pragma once
// Reuse V3's clock, PMU, request and geometry helpers through the frozen shared tree.
#include "size_class_allocator/v3/measurement.hpp"

namespace experiment
{
const bool unlimited=arm=="V3";
const bool keep_new=arm=="KeepNew";
const size_t limit=unlimited?SIZE_MAX:arm=="E0"?0:arm.starts_with("L")?std::stoul(arm.substr(1)):1;

struct Plan
{
    vector<Request> req;
    vector<size_t> slots,order;
    size_t remain;
    u64 hash=42;
    explicit Plan(const Case& c)
        :req(trace_for(c.work,std::max(length,c.n))),slots(positions(c.n)),order(c.n),remain(c.n/2)
    {
        std::iota(order.begin(),order.end(),0);
        if(c.order=="RandomHalf") order=permutation(c.n);
        if(c.order=="HighWater" || c.order=="LongLived") remain=c.n/32;
        if(c.order=="LongLived")
            std::stable_partition(order.begin(),order.end(),[](size_t i){return i%32==0;});
        if(c.order=="Drain") remain=0;
        digest(hash,req);digest(hash,slots);digest(hash,order);
    }
};
bool controlled(const Case& c)
{
    return c.mode=="Reclaim" || c.mode=="Growth" || c.mode=="Regrow" ||
           c.mode=="Replace" || c.mode=="Reuse" || c.mode=="Access" || c.mode=="UpstreamFree";
}
bool batch(const Case& c){return c.mode=="Cold" || c.mode=="Warm" || c.mode=="Repeated" || c.mode=="Cycle";}
bool replacement(const Case& c){return c.mode=="Churn" || c.mode=="NonEmpty" || c.mode=="Retained";}
size_t units(const Case& c,const Plan& p)
{
    if(batch(c)) return c.n;
    if(c.mode=="Regrow") return c.n-p.remain;
    if(c.mode=="Reuse" || c.mode=="Access") return capacity(p.req.front().bytes);
    return controlled(c)?1:length;
}

template<class A> void fill(A& a,const Plan& p,vector<Live>& live)
{
    for(size_t i=0;i<live.size();++i) live[i]=get(a,p.req[i]);
}
template<class A> void drain(A& a,vector<Live>& live)
{
    for(auto x:live) put(a,x);
}
template<class A,class Alloc,class Free> void operations(A& a,const Case& c,const Plan& p,vector<Live>& live,Alloc alloc,Free free)
{
    if(batch(c))
    {
        for(size_t i=0;i<c.n;++i) alloc(a,live[i],p.req[i]);
        for(auto x:live) free(a,x);
    }
    else if(c.mode=="Churn")
    {
        for(size_t i=0;i<length;++i)
        {
            auto& x=live[p.slots[i]];
            free(a,x);
            alloc(a,x,p.req[i]);
        }
    }
    else if(replacement(c))
    {
        auto& x=live.back();
        for(size_t i=0;i<length;++i)
        {
            free(a,x);
            alloc(a,x,p.req[i]);
        }
    }
    else
    {
        Live x{};
        for(size_t i=0;i<length;++i)
        {
            alloc(a,x,p.req[i]);
            free(a,x);
        }
    }
}
template<class A> void pass(A& a,const Case& c,const Plan& p,vector<Live>& live)
{
    operations(a,c,p,live,[](auto& obj,Live& x,Request r){x=get(obj,r);},
                         [](auto& obj,Live x){put(obj,x);});
}
template<class A> void warm(A& a,const Case& c,const Plan& p,vector<Live>& live)
{
    if(replacement(c)) fill(a,p,live);
    if(c.mode!="Cold") pass(a,c,p,live);
}
template<class A,class F> void fresh(F action)
{
    if constexpr(std::is_same_v<A,Direct>)
    {
        Direct obj;
        action(obj);
    }
    else
    {
        PMR obj;
        action(static_cast<Resource&>(obj));
    }
}

// A fresh fixture for each measured event. Raw storage preparation is excluded.
template<class A,class Event,class Observe> void fixture(A& a,const Case& c,const Plan& p,vector<Live>& live,
                 vector<unsigned char>& scratch,Event event,Observe observe)
{
    auto interfere=[&]
    {
        u64 sum=0;
        for(size_t i=0;i<scratch.size();i+=64) sum+=scratch[i];
        benchmark::DoNotOptimize(sum);
        benchmark::ClobberMemory();
    };
    if(c.mode=="Regrow")
    {
        fill(a,p,live);
        observe("peak");
        for(size_t k=p.remain;k<c.n;++k) put(a,live[p.order[k]]);
        observe("before");
        event([&]{for(size_t k=p.remain;k<c.n;++k){auto i=p.order[k];live[i]=get(a,p.req[i]);}});
        observe("after");
        return;
    }
    const auto req=p.req.front();
    const auto n=capacity(req.bytes);
    check(live.size()==2*n,"fixture capacity");
    for(auto& x:live)
    {
        x=get(a,req);
        std::memset(x.p,0x39,req.bytes);
    }
    benchmark::ClobberMemory();
    observe("peak");
    for(size_t i=0;i<n;++i) put(a,live[i]);
    if(c.order=="Between") interfere();
    for(size_t i=n;i+1<2*n;++i) put(a,live[i]);
    observe("before_replacement");
    if(c.mode=="Reclaim" || c.mode=="Replace" || c.mode=="UpstreamFree")
    {
        event([&]{put(a,live.back());});
        observe("after");
        return;
    }
    put(a,live.back());
    observe("replacement");
    if(c.order=="After") interfere();
    auto refill=[&]{for(size_t i=0;i<n;++i)live[i]=get(a,req);};
    if(c.mode=="Growth")
    {
        refill();
        observe("before");
        event([&]{live[n]=get(a,req);});
    }
    else if(c.mode=="Reuse")
    {
        observe("before");
        event(refill);
    }
    else
    {
        refill();
        observe("before");
        event([&]
        {
            u64 sum=0;
            for(size_t i=0;i<n;++i)
            {
                auto* data=static_cast<unsigned char*>(live[i].p);
                std::memset(data,int(i%251),req.bytes);
                benchmark::ClobberMemory();
                sum+=data[0]+data[req.bytes-1];
            }
            benchmark::DoNotOptimize(sum);
        });
    }
    observe("after");
}
}
