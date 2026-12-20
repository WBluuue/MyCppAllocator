#include "locality.hpp"
using namespace experiment;
int main(int argc,char** argv)
try
{
    cout<<std::setprecision(15);
    if(argc==2 && string(argv[1])=="validate"){validate();return 0;}
    if(argc==2 && string(argv[1])=="traces")
    {
        for(auto& w:v2bench::memory_workloads)
        {
            for(auto r:trace_for(w,16384)) cout<<w<<','<<r.bytes<<','<<r.alignment<<'\n';
        }
        for(auto n:{256,1024,4096,16384}) for(auto i:positions(n)) cout<<"slot,"<<n<<','<<i<<'\n';
        return 0;
    }
    check(argc==8,"action mode workload n api order duration_ns_or_samples");
    string action=argv[1];
    Case c{argv[2],argv[3],argv[5],argv[6],std::stoul(argv[4])};
    auto arg=std::stoull(argv[7]);
    if(c.mode=="Timer")
    {
        vector<u64> ns(arg);
        for(auto& x:ns)x=latency([]{});
        samples(ns);cout<<"samples="<<arg<<'\n';
    }
    else if(c.api=="Visit")
        traverse(c,action=="trace",arg);
    else if(action=="trace") replay(c);
    else
    {
        auto invoke=[&](auto& a){speed(c,a,action=="latency"?0:arg,action=="latency"?arg:0);};
        if(c.api=="Direct"){Direct a;invoke(a);}
        else{PMR a;invoke(static_cast<Resource&>(a));}
    }
    return 0;
}
catch(const std::exception& e)
{
    std::cerr<<e.what()<<'\n';return 1;
}
