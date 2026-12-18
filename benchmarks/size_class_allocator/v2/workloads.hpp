#pragma once
#include "size_class_allocator/common/pools.hpp"
#include <limits>
#include <numeric>
#include <set>

namespace v2bench
{
using namespace lab;
inline const string version=ALLOCATOR_VERSION==1?"V1":"V2";
inline const vector<string> workload_names{"Fixed64A8","Uniform","Sequential","Shuffled","Random8",
                                           "Skewed","MixedAlignment","MixedBypass"};
inline const vector<string> memory_workloads{"Fixed64A8","Uniform","Random8","Skewed","MixedAlignment","MixedBypass"};
inline vector<Request> requests(const string& name,size_t n=length)
{
    constexpr Request uniform[]={{8,8},{16,16},{24,8},{32,32},{64,64},{96,32},{256,16},{512,64}};
    constexpr Request large[]={{513,8},{4096,16},{32,128}};
    constexpr size_t hot[]={17,33,65,73,81,129,257};
    std::mt19937 rng(42);
    vector<Request> result(n);
    for(size_t i=0;i<n;++i)
    {
        if(name=="Fixed64A8")
            result[i]={64,8};
        else if(name=="Uniform")
            result[i]=uniform[i%8];
        else if(name=="Sequential" || name=="Shuffled")
            result[i]={i%512+1,8};
        else if(name=="Skewed")
        {
            const auto b=std::uniform_int_distribution<>(0,9)(rng)<8
                ?hot[std::uniform_int_distribution<>(0,6)(rng)]
                :size_t(std::uniform_int_distribution<>(1,512)(rng));
            result[i]={b,8};
        }
        else if(name=="Random8" || name=="MixedAlignment" || name=="MixedBypass")
        {
            if(name=="MixedBypass" && std::uniform_int_distribution<>(0,9)(rng)==0)
                result[i]=large[std::uniform_int_distribution<>(0,2)(rng)];
            else
            {
                const size_t b=std::uniform_int_distribution<>(1,512)(rng);
                const size_t a=name=="Random8"?8:size_t{1}<<std::uniform_int_distribution<>(0,6)(rng);
                result[i]={b,a};
            }
        }
        else
            throw std::invalid_argument(name);
    }
    if(name=="Shuffled")
        std::shuffle(result.begin(),result.end(),rng);
    return result;
}
struct Scenario
{
    string mode,workload;
    size_t n;
};
inline const vector<Scenario> allocation_cases{
    {"Interleaved","Fixed64A8",4096},{"Interleaved","Uniform",4096},{"Interleaved","Random8",4096},
    {"Interleaved","Skewed",4096},{"Interleaved","MixedAlignment",4096},{"Interleaved","MixedBypass",4096},
    {"Cold","Fixed64A8",4096},{"Cold","MixedAlignment",256},{"Cold","MixedAlignment",4096},
    {"Cold","Skewed",1024},
    {"Batch","Fixed64A8",4096},{"Batch","MixedAlignment",256},{"Batch","MixedAlignment",4096},
    {"Batch","Skewed",1024},
    {"Churn","MixedAlignment",256},{"Churn","MixedAlignment",4096},{"Churn","Skewed",1024},
    {"Churn","MixedBypass",256},{"Churn","MixedBypass",4096}
};
inline const vector<Scenario> latency_cases{
    {"Interleaved","Fixed64A8",4096},{"Interleaved","MixedAlignment",4096},
    {"Churn","MixedAlignment",256},{"Churn","MixedBypass",4096}
};
inline vector<string> arms()
{
    vector<string> result{"Direct","PMR"};
#if ALLOCATOR_VERSION==2
    result.insert(result.end(),{"StdPool","NewDelete"});
#endif
    return result;
}
inline string arm_name(const string& arm)
{
    return arm=="Direct" || arm=="PMR"?version+arm:arm;
}
inline string local_arm(const string& arm)
{
    for(const auto& candidate:arms())
        if(arm_name(candidate)==arm)
            return candidate;
    throw std::invalid_argument(arm);
}
inline size_t iteration_units(const Scenario& row)
{
    return row.mode=="Batch" || row.mode=="Cold"?row.n:length;
}
inline void validate_trace(const vector<Request>& t)
{
    for(auto r:t)
        check(std::has_single_bit(r.alignment),"invalid alignment");
}
}
