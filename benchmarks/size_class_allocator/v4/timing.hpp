#pragma once
#include "workload.hpp"

namespace experiment
{
struct PhaseMeter
{
    u64 ns=0,rounds=0;
    long minor=0,major=0;
    template<class F> void measure(F f)
    {
        Fault before;
        ns+=latency(f);
        Fault after;
        minor+=after.minor()-before.minor();
        major+=after.major()-before.major();
        ++rounds;
    }
    void output(size_t n)const
    {
        cout<<" ns="<<ns<<" rounds="<<rounds<<" per_round="<<n<<" minor="<<minor<<" major="<<major;
    }
};

template<class A> void standard(const Case& c,A& a,const string& action,u64 arg)
{
    Plan p(c);
    vector<Live> live(c.n);
    const auto n=units(c,p);
    cout<<"hash="<<p.hash;
    warm(a,c,p,live);
    auto perform=[&](auto event)
    {
        if(c.mode=="Cold") fresh<A>([&](auto& obj){event([&]{pass(obj,c,p,live);});});
        else event([&]{pass(a,c,p,live);});
    };
    if(action=="speed")
    {
        Meter meter(n,arg);
        // In Cold, object creation and destruction remain outside the interval.
        if(c.mode=="Cold")
            do perform([&](auto op){meter.measure(op);});while(meter.ns<arg);
        else meter.timed([&]{pass(a,c,p,live);});
        meter.output();
    }
    else if(action=="pmu")
    {
        const size_t repeats=std::max(size_t{1},(arg+n-1)/n);
        for(bool cache:{false,true})
        {
            Counters pm(cache);
            if(c.mode=="Cold")
                for(size_t j=0;j<repeats;++j)
                    perform([&](auto op){pm.enable(true);op();pm.enable(false);});
            else
            {
                pm.enable(true);
                for(size_t j=0;j<repeats;++j)pass(a,c,p,live);
                pm.enable(false);
            }
            pm.output();
        }
        cout<<" counted_units="<<repeats*n;
    }
    else if(action=="latency")
    {
        vector<u64> times(arg*2);
        size_t ai=0,di=0;
        auto sample=[&](auto& obj)
        {
            operations(obj,c,p,live,[&](auto& alloc,Live& x,Request r)
            {
                auto t=latency([&]{x=get(alloc,r);});
                if(ai<arg)times[ai++]=t;
            },[&](auto& alloc,Live x)
            {
                auto t=latency([&]{put(alloc,x);});
                if(di<arg)times[arg+di++]=t;
            });
        };
        while(ai<arg || di<arg)
        {
            if(c.mode=="Cold")fresh<A>(sample);
            else sample(a);
        }
        samples(times);
        cout<<" samples="<<times.size()<<" split=1";
    }
    if(replacement(c)) drain(a,live);
    cout<<'\n';
}

struct TimedUpstream final:Resource
{
    bool armed=false;
    u64 elapsed=0;
    size_t returns=0;
    void* do_allocate(size_t b,size_t a)override{return system_resource()->allocate(b,a);}
    void do_deallocate(void* p,size_t b,size_t a)override
    {
        if(armed)
        {
            elapsed+=latency([&]{system_resource()->deallocate(p,b,a);});
            ++returns;
        }
        else system_resource()->deallocate(p,b,a);
    }
    bool do_is_equal(const Resource& other)const noexcept override{return this==&other;}
};

void event_study(const Case& c,const string& action,u64 arg)
{
    Plan p(c);
    const auto n=units(c,p);
    vector<Live> live(c.mode=="Regrow"?c.n:2*capacity(p.req.front().bytes));
    vector<unsigned char> scratch(256*1024);
    for(size_t i=0;i<scratch.size();++i)scratch[i]=static_cast<unsigned char>(i/64);
    cout<<"hash="<<p.hash;
    auto trial=[&](auto event)
    {
        Direct a;
        fixture(a,c,p,live,scratch,event,[](const char*){});
    };
    if(action=="speed")
    {
        PhaseMeter meter;
        for(size_t i=0;i<arg;++i)trial([&](auto op){meter.measure(op);});
        meter.output(n);
    }
    else if(action=="pmu")
    {
        for(bool cache:{false,true})
        {
            Counters pm(cache);
            for(size_t i=0;i<arg;++i)trial([&](auto op){pm.enable(true);op();pm.enable(false);});
            pm.output();
        }
        cout<<" counted_units="<<arg*n;
    }
    else
    {
        vector<u64> times(arg);
        for(auto& t:times)
        {
            if(c.mode=="UpstreamFree")
            {
                TimedUpstream upstream;
                Direct a(upstream);
                fixture(a,c,p,live,scratch,[&](auto op)
                {
                    upstream.armed=true;
                    op();
                    upstream.armed=false;
                    check(upstream.returns==1,"replacement must return exactly one page");
                    t=upstream.elapsed;
                },[](const char*){});
            }
            else trial([&](auto op){t=latency(op);});
        }
        samples(times);
        cout<<" samples="<<times.size()<<" split=0";
    }
    cout<<'\n';
}
}
