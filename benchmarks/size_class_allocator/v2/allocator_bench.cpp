#include "workloads.hpp"
#include "size_class_allocator/v1/operations.hpp"
#include <list>
#include <iostream>
#include <unordered_map>
using namespace v2bench;

static void allocation(State& s,const string& arm,const Scenario& row)
{
    auto t=requests(row.workload);
    auto factory=[&](auto f){dispatch(arm,t.front(),*system_resource(),f);};
    if(row.mode=="Cold") cold(s,factory,t,row.n);
    else factory([&](auto& a){warm(s,a,row.mode,t,row.n);});
}

static vector<Scenario> lifecycle_cases()
{
    return {{"Construct","Empty",0},{"Destroy","Empty",0},{"Release","Empty",0},
            {"Release","Uniform",256},{"Release","MixedAlignment",4096},
            {"Release","AllClasses",sc::count},{"Destroy","AllClasses",sc::count}};
}
static void lifecycle(State& s,const Scenario& row)
{
    vector<Request> t;
    if(row.workload=="AllClasses")
        for(size_t i=0;i<sc::count;++i) t.push_back({sc::block_size(i),8});
    else if(row.n) t=requests(row.workload,row.n);
    std::set<size_t> active;
    for(auto r:t) active.insert(sc::index(r.bytes,r.alignment));
    std::optional<Direct> a;
    auto construct=[&]
    {
        auto* p=&a.emplace();
        benchmark::DoNotOptimize(p);
        benchmark::ClobberMemory();
    };
    int64_t ns=0;
    for(auto _:s)
    {
        if(row.mode=="Construct")
        {
            ns+=elapsed(construct);
            a.reset();
        }
        else
        {
            construct();
            for(auto r:t) get(*a,r);
            if(row.mode=="Destroy")
                ns+=elapsed([&]{a.reset();});
            else
            {
                ns+=elapsed([&]{a->release();});
                a.reset();
            }
        }
    }
    event(s,ns);
    s.counters["active_classes"]=active.size();
    s.counters["static_bytes"]=sizeof(Direct);
}

struct ContainerCase
{
    string kind,mode;
    int n;
};
static const vector<ContainerCase> container_cases{
    {"Vector","Push",128},{"Vector","Reserve",128},{"Vector","Push",1024},{"Vector","Reserve",1024},
    {"Vector","Reuse",1024},{"List","Build",1024},{"List","Churn",1024},
    {"Map","Build",1024},{"Map","Reserve",1024},{"Map","Churn",1024},
    {"String","Assign",8},{"String","Assign",32},{"String","Assign",80},
    {"String","Assign",1024},{"String","Append",1024}
};
template<class C> void observe(C& c)
{
    auto* p=&c;
    benchmark::DoNotOptimize(p);
    benchmark::ClobberMemory();
}
static void containers(State& s,Resource& up,const ContainerCase& row)
{
    const auto [kind,mode,n]=row;
    vector<int> keys(n);
    std::iota(keys.begin(),keys.end(),0);
    std::mt19937 rng(42);
    std::shuffle(keys.begin(),keys.end(),rng);
    Tracker front(&up);
    size_t buckets=0;
    bool rehash=false;
    float load=0;
    auto experiment=[&]<bool Probe>(Resource* r)
    {
        std::pmr::vector<int> vec(r);
        std::pmr::list<int> list(r);
        std::pmr::unordered_map<int,int> map(r);
        if(mode=="Reuse") vec.reserve(n);
        if(mode=="Churn")
        {
            if(kind=="List")
                for(int i:keys) list.push_back(i);
            else
                for(int i:keys) map.emplace(i,i);
        }
        const auto before=front.calls;
        auto fill=[&](auto& container)
        {
            for(int i:keys) container.push_back(i);
            observe(container);
            if constexpr(Probe)
                check(std::equal(container.begin(),container.end(),keys.begin(),keys.end()),"container contents");
        };
        auto once=[&]
        {
            if(kind=="Vector")
            {
                if(mode=="Reuse")
                {
                    vec.clear();
                    fill(vec);
                }
                else
                {
                    std::pmr::vector<int> x(r);
                    if(mode=="Reserve") x.reserve(n);
                    fill(x);
                }
            }
            else if(kind=="List")
            {
                if(mode=="Churn")
                {
                    for(int i:keys){list.pop_front();list.push_back(i);}
                    observe(list);
                    if constexpr(Probe)
                        check(std::equal(list.begin(),list.end(),keys.begin(),keys.end()),"list contents");
                }
                else
                {
                    std::pmr::list<int> x(r);
                    fill(x);
                }
            }
            else if(kind=="Map")
            {
                auto update=[&](auto& m)
                {
                    const auto old=m.bucket_count();
                    if(mode=="Reserve") m.reserve(n);
                    for(int i:keys)
                    {
                        if(mode=="Churn") m.erase(i);
                        m.emplace(i,i);
                    }
                    observe(m);
                    if constexpr(Probe)
                    {
                        check(m.size()==keys.size(),"map size");
                        for(int i:keys) check(m.at(i)==i,"map contents");
                        buckets=m.bucket_count();
                        rehash=buckets!=old;
                        load=m.max_load_factor();
                    }
                };
                if(mode=="Churn") update(map);
                else
                {
                    std::pmr::unordered_map<int,int> x(r);
                    update(x);
                }
            }
            else
            {
                std::pmr::string x(r);
                if(mode=="Append")
                    for(int i=0;i<n;++i) x.push_back('x');
                else x.assign(n,'x');
                observe(x);
                if constexpr(Probe)
                    check(x.size()==size_t(n) && std::all_of(x.begin(),x.end(),[](char c){return c=='x';}),"string");
            }
        };
        if constexpr(Probe)
        {
            once();
            s.counters["alloc_calls"]=front.calls-before;
        }
        else for(auto _:s) once();
    };
    experiment.template operator()<true>(&front);
    front.verify();
    experiment.template operator()<false>(&up);
    s.counters["buckets"]=buckets;
    s.counters["max_load_factor"]=load;
    s.counters["rehash"]=rehash;
    items(s,1);
}

static void validate()
{
    for(auto w:workload_names)
    {
        auto t=requests(w,256);
        validate_trace(t);
        check(t==requests(w,256),"reproducibility");
        for(auto arm:arms())
        {
            Tracker tracker;
            dispatch(arm,t.front(),tracker,[&](auto& a)
            {
                vector<Live> live;
                auto take=[&](Request r)
                {
                    auto x=get(a,r);
                    check(reinterpret_cast<uintptr_t>(x.p)%r.alignment==0,"alignment");
                    for(auto y:live)
                    {
                        auto p=reinterpret_cast<uintptr_t>(x.p),q=reinterpret_cast<uintptr_t>(y.p);
                        check(p!=q && (p<q?q-p>=r.bytes:p-q>=y.r.bytes),"overlap");
                    }
                    std::fill_n(static_cast<unsigned char*>(x.p),r.bytes,0x5a);
                    live.push_back(x);
                };
                auto verify=[&](Live x)
                {
                    auto p=static_cast<unsigned char*>(x.p);
                    check(std::all_of(p,p+x.r.bytes,[](unsigned char b){return b==0x5a;}),"data");
                };
                for(auto r:t) take(r);
                const auto pos=positions(t.size());
                for(size_t k=0;k<t.size();++k)
                {
                    const auto i=pos[k];
                    verify(live[i]);
                    put(a,live[i]);
                    live.erase(live.begin()+i);
                    take(t[k]);
                }
                for(auto x:live){verify(x);put(a,x);}
            });
            tracker.verify();
        }
    }
    auto a=requests("Sequential"),b=requests("Shuffled");
    std::sort(a.begin(),a.end());std::sort(b.begin(),b.end());
    check(a==b,"shuffle composition");
    StdPool stdpool;
    std::cout<<version<<" validation passed "<<sc::count<<" classes, sizeof(Allocator)="<<sizeof(Direct)
             <<", std pool options="<<stdpool.options().max_blocks_per_chunk<<','
             <<stdpool.options().largest_required_pool_block
             <<", empty string capacity="<<std::pmr::string{}.capacity()<<'\n';
}

int main(int argc,char** argv)
{
    if(argc==2 && string(argv[1])=="--validate"){validate();return 0;}
    for(auto arm:arms())
        for(auto row:allocation_cases)
            benchmark::RegisterBenchmark(label("B3",arm_name(arm),row.mode,row.workload,row.n).c_str(),
                                         [=](State& s){allocation(s,arm,row);});
    for(auto row:lifecycle_cases())
        benchmark::RegisterBenchmark(label("B4",version+"Direct",row.mode,row.workload,row.n).c_str(),
                                     [=](State& s){lifecycle(s,row);});
    for(auto arm:arms())
        if(arm!="Direct")
            for(auto row:container_cases)
                benchmark::RegisterBenchmark(label("B5",arm_name(arm),row.mode,row.kind,row.n).c_str(),
                                             [=](State& s)
                                             {
                                                 resource(arm,*system_resource(),[&](Resource& r){containers(s,r,row);});
                                             });
    return run(argc,argv);
}
