#pragma once
#include "workloads.hpp"
namespace v2bench
{
enum class Mapper {Arithmetic,Piecewise,Bitwise,LUT};
inline vector<std::pair<string,Mapper>> mappers()
{
#if ALLOCATOR_VERSION==1
    return {{"V1Arithmetic",Mapper::Arithmetic}};
#else
    return {{"V2Piecewise",Mapper::Piecewise},{"V2Bitwise",Mapper::Bitwise},{"V2LUT",Mapper::LUT}};
#endif
}
inline constexpr std::array<size_t,20> grouped{8,16,24,32,40,48,56,64,80,96,112,128,160,192,224,256,320,384,448,512};
inline size_t reference_index(size_t b,size_t a)
{
    if(b>512 || a>64)
        return ALLOCATOR_VERSION==1?64:20;
    for(size_t i=0;i<(ALLOCATOR_VERSION==1?64:20);++i)
    {
        const auto size=ALLOCATOR_VERSION==1?(i+1)*8:grouped[i];
        if(size>=b && size%a==0)
            return i;
    }
    throw std::logic_error("no compatible class");
}
template<Mapper M> inline size_t pure(size_t b)
{
    if constexpr(M==Mapper::Arithmetic)
        return (b>>3)-1;
    else if constexpr(M==Mapper::Piecewise)
    {
        if(b<=64) return (b-1)>>3;
        if(b<=128) return 8+((b-65)>>4);
        if(b<=256) return 12+((b-129)>>5);
        return 16+((b-257)>>6);
    }
    else if constexpr(M==Mapper::Bitwise)
    {
        const auto q=(b>>3)-1;
        if(q<8) return q;
        const auto group=std::bit_width(q)-4;
        return 4+4*group+(q>>(group+1));
    }
    else
    {
#if ALLOCATOR_VERSION==2
        return sc::index_table[(b>>3)-1];
#else
        throw std::logic_error("LUT requires V2");
#endif
    }
}
template<Mapper M> inline size_t full(size_t b,size_t a)
{
    if constexpr(M==Mapper::Arithmetic || M==Mapper::LUT)
        return sc::index(b,a);
    else
    {
        if(b>512 || a>64) return 20;
        b=std::max(b,size_t{1});
        a=std::max(a,size_t{8});
        return pure<M>((b+a-1)&~(a-1));
    }
}
template<class F> void with_mapper(Mapper mapper,F&& f)
{
#if ALLOCATOR_VERSION==1
    check(mapper==Mapper::Arithmetic,"wrong mapper");
    f.template operator()<Mapper::Arithmetic>();
#else
    switch(mapper)
    {
        case Mapper::Piecewise: f.template operator()<Mapper::Piecewise>();break;
        case Mapper::Bitwise: f.template operator()<Mapper::Bitwise>();break;
        case Mapper::LUT: f.template operator()<Mapper::LUT>();break;
        default: throw std::invalid_argument("wrong mapper");
    }
#endif
}
inline vector<Request> mapping_trace(const string& workload,bool aligned)
{
    auto t=requests(workload);
    if(workload=="MixedBypass")
    {
        // Exercise zero size and extreme bypass values in addition to ordinary mixed requests.
        t[0]={0,1};t[1]={0,64};t[2]={0,128};
        t[3]={std::numeric_limits<size_t>::max(),8};
    }
    if(aligned)
    {
        for(auto& r:t)
        {
            check(r.bytes<=512 && r.alignment<=64,"pure mapping precondition");
            auto a=std::max(r.alignment,size_t{8});
            r.bytes=(std::max(r.bytes,size_t{1})+a-1)&~(a-1);
        }
    }
    return t;
}
template<Mapper M,bool Full> void map_pass(const vector<Request>& trace)
{
    for(auto r:trace)
    {
        benchmark::DoNotOptimize(r.bytes);
        size_t index;
        if constexpr(Full)
        {
            benchmark::DoNotOptimize(r.alignment);
            index=full<M>(r.bytes,r.alignment);
        }
        else
            index=pure<M>(r.bytes);
        benchmark::DoNotOptimize(index);
    }
}
template<Mapper M> void verify_mapping()
{
    for(size_t b=8;b<=512;b+=8)
        check(pure<M>(b)==reference_index(b,1),"pure mapping");
    for(int bit=0;bit<std::numeric_limits<size_t>::digits;++bit)
    {
        const size_t a=size_t{1}<<bit;
        for(size_t b=0;b<=512;++b)
            check(full<M>(b,a)==reference_index(b,a),"full mapping");
        for(auto b:{size_t{513},size_t{1024},SIZE_MAX-1,SIZE_MAX})
            check(full<M>(b,a)==reference_index(b,a),"sentinel");
    }
}
}
