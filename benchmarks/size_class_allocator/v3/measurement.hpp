#pragma once
#include <mycppallocator/fixed_block_pool.hpp>
#include "size_class_allocator/v2/workloads.hpp"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <linux/perf_event.h>
#include <map>
#include <deque>
#include <list>
#include <numeric>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
using namespace lab;
using u64=std::uint64_t;
using std::cout;

namespace experiment
{
const string arm=ARM;
constexpr size_t classes[]={8,16,24,32,40,48,56,64,80,96,112,128,160,192,224,256,320,384,448,512};
size_t block(Request r)
{
    if(r.alignment<=64)
        for(auto b:classes) if(b>=r.bytes && b%r.alignment==0) return b;
    return 0;
}
#ifdef OLD_POOL
constexpr size_t header=0,pool_bytes=sizeof(Fixed);
size_t unit_bytes(size_t b){return b*std::max(size_t(16),4096/b);}
size_t unit_align(size_t b){return std::min(b&-b,size_t(64));}
#else
constexpr size_t header=(sizeof(sc::PoolPage)+63)/64*64,pool_bytes=sizeof(sc::PagePool);
size_t unit_bytes(size_t b)
{
    if(arm=="K4") return 4096;
    if(arm=="K8") return 8192;
    return b<=256?4096:8192;
}
size_t unit_align(size_t b){return unit_bytes(b);}
#endif
size_t capacity(size_t b){return (unit_bytes(b)-header)/b;}
size_t os_page=::sysconf(_SC_PAGESIZE);
struct Case
{
    string mode,work,api,order;
    size_t n;
};
vector<size_t> permutation(size_t n,unsigned seed=42)
{
    vector<size_t> v(n);
    std::iota(v.begin(),v.end(),0);
    std::shuffle(v.begin(),v.end(),std::mt19937(seed));
    return v;
}
vector<Request> trace_for(const string& w,size_t n)
{
    if(w.starts_with("Fixed")) return vector<Request>(n,{std::stoul(w.substr(5)),8});
    return v2bench::requests(w,n);
}
inline u64 mix(u64 h,u64 x){return (h^x)*1099511628211ULL;}
template<class T> void digest(u64& h,const vector<T>& v)
{
    for(auto x:v)
    {
        if constexpr(std::is_same_v<T,Request>) h=mix(mix(h,x.bytes),x.alignment);
        else h=mix(h,x);
    }
}
inline u64 now(clockid_t c=CLOCK_THREAD_CPUTIME_ID)
{
    timespec t;
    clock_gettime(c,&t);
    return u64(t.tv_sec)*1000000000+t.tv_nsec;
}
struct Fault
{
    rusage r{};
    Fault(){getrusage(RUSAGE_THREAD,&r);}
    long minor()const{return r.ru_minflt;}
    long major()const{return r.ru_majflt;}
};

// CPU 20 on Raptor Lake HX. Check selectors against perf stat -vv before use.
// Counts are from separate, user-only, thread-scoped passes after timing.
struct Counters
{
    struct Event{const char* name;unsigned type;u64 config;int fd=-1;};
    Event events[4]{};
    int leader=-1;
    Counters(bool cache)
    {
        if(!std::getenv("ATOM_TYPE")) return;
        unsigned pmu=std::stoul(std::getenv("ATOM_TYPE"));
        const u64 prefix=u64(pmu)<<32;
        if(cache)
        {
            events[0]={"l1_miss",pmu,0x08d1};
            events[1]={"l3_miss",pmu,0x20d2};
            events[2]={"walk",pmu,0x0e08};
            events[3]={"llc_load_miss",PERF_TYPE_HW_CACHE,prefix|0x10002};
        }
        else
        {
            events[0]={"cycles",PERF_TYPE_HARDWARE,prefix|PERF_COUNT_HW_CPU_CYCLES};
            events[1]={"instructions",PERF_TYPE_HARDWARE,prefix|PERF_COUNT_HW_INSTRUCTIONS};
            events[2]={"branches",PERF_TYPE_HARDWARE,prefix|PERF_COUNT_HW_BRANCH_INSTRUCTIONS};
            events[3]={"branch_misses",PERF_TYPE_HARDWARE,prefix|PERF_COUNT_HW_BRANCH_MISSES};
        }
        for(auto& e:events)
        {
            perf_event_attr a{};
            a.size=sizeof(a);a.type=e.type;a.config=e.config;
            a.exclude_kernel=1;a.exclude_hv=1;a.disabled=leader<0;
            a.read_format=PERF_FORMAT_TOTAL_TIME_ENABLED|PERF_FORMAT_TOTAL_TIME_RUNNING;
            e.fd=syscall(SYS_perf_event_open,&a,0,-1,leader,0);
            if(e.fd<0) std::cerr<<e.name<<": "<<strerror(errno)<<'\n';
            else if(leader<0) leader=e.fd;
        }
    }
    void enable(bool on)
    {
        if(leader>=0) check(ioctl(leader,on?PERF_EVENT_IOC_ENABLE:PERF_EVENT_IOC_DISABLE,PERF_IOC_FLAG_GROUP)==0,"ioctl");
    }
    void output()
    {
        for(auto e:events) if(e.name)
        {
            u64 d[3]{};
            bool ok=e.fd>=0 && read(e.fd,d,sizeof d)==sizeof d && d[2] && d[1];
            cout<<" "<<e.name<<"="<<(ok?std::to_string(d[0]):"NA")
                <<" "<<e.name<<"_enabled="<<d[1]<<" "<<e.name<<"_running="<<d[2];
        }
    }
    ~Counters(){for(auto e:events) if(e.fd>=0) close(e.fd);}
};
struct Meter
{
    u64 ns=0,rounds=0,units,goal;
    long minor=0,major=0;
    Meter(size_t units,u64 goal):units(units),goal(goal){}
    template<class F> void measure(F f,size_t count=1)
    {
        Fault a;
        auto start=now();
        for(size_t i=0;i<count;++i) f();
        auto end=now();
        Fault b;
        ns+=end-start;
        rounds+=count;
        minor+=b.minor()-a.minor();major+=b.major()-a.major();
    }
    template<class F> void timed(F f)
    {
        const size_t count=goal?std::max(size_t(1),32768/units):1;
        do measure(f,count);while(ns<goal);
    }
    void output()const
    {
        cout<<" ns="<<ns<<" rounds="<<rounds<<" per_round="<<units<<" minor="<<minor<<" major="<<major;
    }
};
template<class F> void count_events(size_t units,bool locality,F run)
{
    if(!std::getenv("ATOM_TYPE")) return;
    size_t passes=std::max(size_t(1),(262144+units-1)/units);
    for(int k=0;k<=(locality?1:0);++k)
    {
        Counters counters(k);
        run(counters,passes);
        counters.output();
    }
    cout<<" counted_units="<<passes*units;
}
void samples(const vector<u64>& times)
{
    std::ofstream f(std::getenv("SAMPLES"),std::ios::binary);
    f.write(reinterpret_cast<const char*>(times.data()),times.size()*sizeof(u64));
    check(bool(f),"latency write");
}
template<class F> u64 latency(F f)
{
    auto a=now(CLOCK_MONOTONIC);
    f();
    benchmark::ClobberMemory();
    return now(CLOCK_MONOTONIC)-a;
}
} // namespace experiment
