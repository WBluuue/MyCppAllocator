#include "workloads.hpp"
#include <iostream>
using namespace v2bench;
int main(int argc,char** argv)
{
    if(argc==2 && string(argv[1])=="--list")
    {
        std::cout<<"B3Latency/"<<version<<"Clock/Empty/Timer/0\n";
        for(auto a:arms())
            for(auto row:latency_cases)
                std::cout<<label("B3Latency",arm_name(a),row.mode,row.workload,row.n)<<'\n';
        return 0;
    }
    if(argc!=6) return 1;
    string arm=argv[1],mode=argv[2],workload=argv[3];
    size_t n=std::stoull(argv[4]),count=std::stoull(argv[5]);
    vector<int64_t> samples(count);
    if(arm==version+"Clock")
        for(auto& ns:samples) ns=elapsed([]{});
    else
    {
        auto t=requests(workload);
        dispatch(local_arm(arm),t.front(),*system_resource(),[&](auto& a)
        {
            if(mode=="Interleaved")
            {
                for(auto r:t) put(a,get(a,r));
                for(size_t i=0;i<count;++i)
                {
                    const auto r=t[i%length];
                    samples[i]=elapsed([&]{put(a,get(a,r));});
                }
            }
            else if(mode=="Churn")
            {
                vector<Live> live(n);
                auto pos=positions(n);
                for(size_t i=0;i<n;++i) live[i]=get(a,t[i]);
                for(size_t i=0;i<length;++i)
                {
                    auto& x=live[pos[i]];
                    put(a,x);x=get(a,t[i]);
                }
                for(size_t i=0;i<count;++i)
                {
                    auto& x=live[pos[i%length]];
                    auto r=t[i%length];
                    samples[i]=elapsed([&]{put(a,x);x=get(a,r);});
                }
                for(auto x:live) put(a,x);
            }
            else throw std::invalid_argument(mode);
        });
    }
    std::cout<<"sample,ns\n";
    for(size_t i=0;i<count;++i) std::cout<<i<<','<<samples[i]<<'\n';
}
