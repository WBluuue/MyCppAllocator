#include "mapping.hpp"
#include <iostream>
using namespace v2bench;
int main()
{
    std::cout<<"kind,workload,n,index,bytes,alignment,value\n";
    auto emit=[](const string& kind,const string& w,const vector<Request>& trace)
    {
        for(size_t i=0;i<trace.size();++i)
            std::cout<<kind<<','<<w<<','<<trace.size()<<','<<i<<','<<trace[i].bytes<<','<<trace[i].alignment<<",N/A\n";
    };
    for(auto w:workload_names)
    {
        emit("Request",w,requests(w));
        if(w!="Uniform")
        {
            emit("FullMapping",w,mapping_trace(w,false));
            if(w!="MixedBypass") emit("PureMapping",w,mapping_trace(w,true));
        }
    }
    for(auto w:memory_workloads) emit("MemoryPrefix",w,requests(w,16384));
    for(size_t n:{256,1024,4096})
    {
        auto slots=positions(n);
        for(size_t i=0;i<slots.size();++i)
            std::cout<<"ChurnSlot,Slot,"<<n<<','<<i<<",N/A,N/A,"<<slots[i]<<'\n';
    }
    for(size_t n:{128,1024})
    {
        vector<int> keys(n);
        std::iota(keys.begin(),keys.end(),0);
        std::mt19937 rng(42);
        std::shuffle(keys.begin(),keys.end(),rng);
        for(size_t i=0;i<keys.size();++i)
            std::cout<<"ContainerKey,Key,"<<n<<','<<i<<",N/A,N/A,"<<keys[i]<<'\n';
    }
}
