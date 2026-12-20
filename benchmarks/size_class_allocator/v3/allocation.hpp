#pragma once
#include "measurement.hpp"
namespace experiment
{
struct Plan
{
    vector<Request> req;
    vector<size_t> pos,order,holes;
    u64 hash=42;
    explicit Plan(const Case& c)
        :req(trace_for(c.work,std::max(length,2*c.n))),pos(positions(c.n)),order(c.n),holes(permutation(2*c.n))
    {
        std::iota(order.begin(),order.end(),0);
        if(c.order=="LIFO") std::reverse(order.begin(),order.end());
        if(c.order=="Random") order=permutation(c.n);
        digest(hash,req);digest(hash,pos);digest(hash,order);digest(hash,holes);
    }
};
template<class A> inline void replace(A& a,Live& x,Request r)
{
    put(a,x);
    x=get(a,r);
}
template<class A> void speed(const Case& c,A& a,u64 goal,size_t sample_count)
{
    const size_t n=c.n;
    Plan p(c);
    vector<Live> live(n),keep;
    auto fill=[&](auto& alloc)
    {
        for(size_t i=0;i<n;++i) live[i]=get(alloc,p.req[i]);
    };
    auto drain=[&](auto& alloc)
    {
        for(auto i:p.order) put(alloc,live[i]);
    };
    auto bulk=[&]{fill(a);drain(a);};
    auto inter=[&]
    {
        for(size_t i=0;i<length;++i) put(a,get(a,p.req[i]));
    };
    auto churn=[&]
    {
        for(size_t i=0;i<length;++i) replace(a,live[p.pos[i]],p.req[i]);
    };
    auto toggle=[&]
    {
        for(size_t i=0;i<length;++i) replace(a,live.back(),p.req[i]);
    };
    const bool batch=c.mode=="Cold" || c.mode=="Warm" || c.mode=="Fragmented";
    const bool transition=c.mode=="Flip" || c.mode=="Stable";
    const auto units=batch?n:length;
    if(c.mode=="Fragmented")
    {
        for(size_t i=0;i<2*n;++i) keep.push_back(get(a,p.req[i]));
        for(size_t j=0;j<n;++j) put(a,keep[p.holes[j]]);
    }
    Meter m(units,goal);
    cout<<"hash="<<p.hash;
    auto loop=[&](auto op)
    {
        m.timed(op);
        m.output();
        if(goal) count_events(units,false,[&](Counters& pm,size_t reps)
        {
            pm.enable(true);
            for(size_t j=0;j<reps;++j) op();
            pm.enable(false);
        });
    };
    auto fresh=[&](auto action)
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
    };
    if(c.mode=="Churn" || transition)
    {
        fill(a);
        if(transition) toggle();
        else churn();
    }
    else if(c.mode=="Interleaved") inter();
    else if(c.mode!="Cold") bulk();

    if(sample_count)
    {
        vector<u64> times(sample_count);
        if(batch)
        {
            vector<u64> frees(sample_count);
            for(size_t base=0;base<sample_count;base+=n)
            {
                auto sample_batch=[&](auto& obj)
                {
                    for(size_t i=0;i<n;++i)
                    {
                        auto r=p.req[i];
                        auto t=latency([&]{live[i]=get(obj,r);});
                        if(base+i<sample_count) times[base+i]=t;
                    }
                    for(size_t j=0;j<n;++j)
                    {
                        auto x=live[p.order[j]];
                        auto t=latency([&]{put(obj,x);});
                        if(base+j<sample_count) frees[base+j]=t;
                    }
                };
                if(c.mode=="Cold") fresh(sample_batch);
                else sample_batch(a);
            }
            times.insert(times.end(),frees.begin(),frees.end());
        }
        else for(size_t j=0;j<times.size();++j)
        {
            auto i=j%length;
            auto r=p.req[i];
            if(c.mode=="Interleaved") times[j]=latency([&]{put(a,get(a,r));});
            else
            {
                auto& x=live[transition?n-1:p.pos[i]];
                times[j]=latency([&]{replace(a,x,r);});
            }
        }
        samples(times);
        cout<<" samples="<<times.size();
    }
    else if(c.mode=="Cold")
    {
        do fresh([&](auto& obj){m.measure([&]{fill(obj);drain(obj);});});while(m.ns<goal);
        m.output();
        if(goal)
        {
            count_events(n,false,[&](Counters& pm,size_t reps)
            {
                for(size_t j=0;j<reps;++j) fresh([&](auto& obj)
                {
                    pm.enable(true);fill(obj);drain(obj);pm.enable(false);
                });
            });
            long alloc=0,free=0,amaj=0,fmaj=0;
            for(int j=0;j<32;++j) fresh([&](auto& obj)
            {
                Fault before;fill(obj);Fault mid;drain(obj);Fault after;
                alloc+=mid.minor()-before.minor();free+=after.minor()-mid.minor();
                amaj+=mid.major()-before.major();fmaj+=after.major()-mid.major();
            });
            cout<<" phase_batches=32 alloc_minor="<<alloc<<" free_minor="<<free
                <<" alloc_major="<<amaj<<" free_major="<<fmaj;
        }
    }
    else if(c.mode=="Interleaved") loop(inter);
    else if(c.mode=="Churn") loop(churn);
    else if(transition) loop(toggle);
    else loop(bulk);
    if(transition || c.mode=="Churn") drain(a);
    for(size_t i=n;i<keep.size();++i) put(a,keep[p.holes[i]]);
    cout<<'\n';
}

// Preserved out-of-line release-code witnesses for the ablation.
#ifndef OLD_POOL
extern "C" __attribute__((noinline,used)) void* page_path(sc::PagePool* p){return p->allocate();}
extern "C" __attribute__((noinline,used)) void* direct_path(Direct* p){return p->allocate(64,8);}
#endif
} // namespace experiment
