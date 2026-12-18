#include "mapping.hpp"
#include <iostream>
using namespace v2bench;

// Scalar entry points retained for compiler-generated disassembly.
#if ALLOCATOR_VERSION==1
extern "C" [[gnu::noinline,gnu::used]] size_t arithmetic_pure(size_t b) {return pure<Mapper::Arithmetic>(b);}
extern "C" [[gnu::noinline,gnu::used]] size_t arithmetic_full(size_t b,size_t a) {return full<Mapper::Arithmetic>(b,a);}
#else
extern "C" [[gnu::noinline,gnu::used]] size_t piecewise_pure(size_t b) {return pure<Mapper::Piecewise>(b);}
extern "C" [[gnu::noinline,gnu::used]] size_t piecewise_full(size_t b,size_t a) {return full<Mapper::Piecewise>(b,a);}
extern "C" [[gnu::noinline,gnu::used]] size_t bitwise_pure(size_t b) {return pure<Mapper::Bitwise>(b);}
extern "C" [[gnu::noinline,gnu::used]] size_t bitwise_full(size_t b,size_t a) {return full<Mapper::Bitwise>(b,a);}
extern "C" [[gnu::noinline,gnu::used]] size_t lut_pure(size_t b) {return pure<Mapper::LUT>(b);}
extern "C" [[gnu::noinline,gnu::used]] size_t lut_full(size_t b,size_t a) {return full<Mapper::LUT>(b,a);}
#endif
int main(int argc,char** argv)
{
    if(argc==2 && string(argv[1])=="--validate")
    {
        for(auto [name,m]:mappers())
        {
            with_mapper(m,[&]<Mapper M>{verify_mapping<M>();});
            std::cout<<name<<" passed 64 pure and "<<std::numeric_limits<size_t>::digits*517<<" full checks\n";
        }
        return 0;
    }
    if(argc==6 && string(argv[1])=="--perf")
    {
        string name=argv[2],scope=argv[3],workload=argv[4];
        size_t passes=std::stoull(argv[5]);
        check(scope=="Pure" || scope=="Full","scope");
        auto t=mapping_trace(workload,scope=="Pure");
        for(auto [candidate,m]:mappers())
            if(candidate==name)
            {
                with_mapper(m,[&]<Mapper M>
                {
                    if(scope=="Pure")
                        for(size_t i=0;i<passes;++i) map_pass<M,false>(t);
                    else
                        for(size_t i=0;i<passes;++i) map_pass<M,true>(t);
                });
                std::cout<<"operations,"<<passes*t.size()<<'\n';
                return 0;
            }
        return 1;
    }
    for(auto [name,m]:mappers())
        for(string scope:{"Pure","Full"})
            for(auto w:workload_names)
            {
                // B1 compares six representative distributions, plus a full-path bypass trace.
                if(w=="Uniform" || (scope=="Pure" && w=="MixedBypass")) continue;
                benchmark::RegisterBenchmark(label("B1",name,scope,w,length).c_str(),[=](State& s)
                {
                    auto t=mapping_trace(w,scope=="Pure");
                    with_mapper(m,[&]<Mapper M>
                    {
                        if(scope=="Pure")
                            for(auto _:s) map_pass<M,false>(t);
                        else
                            for(auto _:s) map_pass<M,true>(t);
                    });
                    items(s,length);
                });
            }
    return run(argc,argv);
}
