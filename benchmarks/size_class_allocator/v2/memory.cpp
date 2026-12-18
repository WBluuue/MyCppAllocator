#include "workloads.hpp"
#include <iostream>
#include <map>
using namespace v2bench;

static string ratio(size_t a,size_t b)
{
    return b?std::to_string(double(a)/b):"N/A";
}
static void measure(const Scenario& row)
{
    Tracker tracker;
    Direct allocator(tracker);
    auto t=requests(row.workload,std::max(row.n,length));
    auto pos=positions(row.n);
    vector<Live> live(row.n);
    std::set<size_t> touched;
    auto take=[&](Request r)
    {
        auto i=sc::index(r.bytes,r.alignment);
        if(i!=sc::count) touched.insert(i);
        auto x=get(allocator,r);
        check(reinterpret_cast<uintptr_t>(x.p)%r.alignment==0,"alignment");
        return x;
    };
    auto record=[&](const string& phase,size_t step)
    {
        size_t requested=0,block=0,unpooled=0,unpooled_requested=0,unpooled_blocks=0,pool_objects=0;
        std::map<size_t,size_t> occupied;
        for(auto x:live)
            if(x.p)
            {
                requested+=x.r.bytes;
                auto i=sc::index(x.r.bytes,x.r.alignment);
                if(i==sc::count)
                {
                    ++unpooled;
                    unpooled_requested+=x.r.bytes;
                    unpooled_blocks+=std::max(size_t{1},x.r.bytes);
                }
                else
                {
                    ++pool_objects;
                    ++occupied[i];
                    block+=sc::block_size(i);
                }
            }
        block+=unpooled_blocks;
        check(tracker.live.size()>=unpooled && tracker.current>=unpooled_blocks,"accounting");
        const auto chunks=tracker.live.size()-unpooled;
        const auto chunk_bytes=tracker.current-unpooled_blocks;
        check(block<=tracker.current && requested<=block,"capacity");
        if(phase=="full")
        {
            size_t expected_chunks=0,expected_bytes=0;
            for(auto [i,n]:occupied)
            {
                const auto size=sc::block_size(i),capacity=cap(size);
                const auto c=(n+capacity-1)/capacity;
                expected_chunks+=c;
                expected_bytes+=c*size*capacity;
            }
            check(expected_chunks==chunks && expected_bytes==chunk_bytes,"chunk accounting");
        }
        std::cout<<version<<','<<row.mode<<','<<row.workload<<','<<row.n<<','<<phase<<','<<step<<','
                 <<sizeof(Direct)<<','<<sizeof(Fixed)<<','<<sc::count<<','<<touched.size()<<','<<occupied.size()<<','
                 <<pool_objects<<','<<unpooled<<','<<requested<<','<<requested-unpooled_requested<<','
                 <<unpooled_requested<<','<<block<<','<<block-unpooled_blocks<<','<<unpooled_blocks<<','
                 <<block-requested<<','<<ratio(block-requested,block)<<','<<tracker.current<<','<<tracker.peak<<','
                 <<chunks<<','<<chunk_bytes<<','<<tracker.calls<<','<<tracker.frees<<','<<tracker.total<<','
                 <<ratio(requested,tracker.current)<<'\n';
    };
    record("empty",0);
    for(size_t i=0;i<row.n;++i) live[i]=take(t[i]);
    record("full",0);
    if(row.mode=="Churn")
    {
        for(size_t i=0;i<2*length;++i)
        {
            auto j=i%length;
            auto& x=live[pos[j]];
            put(allocator,x);
            x=take(t[j]);
            if((i+1)%256==0) record("churn",i+1);
        }
    }
    for(size_t i=0;i<row.n;++i)
    {
        put(allocator,live[i]);
        live[i].p=nullptr;
        if(i+1==row.n/2) record("half",0);
    }
    record("drained",0);
    allocator.release();
    touched.clear();
    record("released",0);
    tracker.verify();
}
int main(int argc,char** argv)
{
    bool smoke=argc==2 && string(argv[1])=="--smoke";
    std::cout<<"version,mode,workload,n,phase,step,static_bytes,fixed_pool_bytes,class_count,active_pools,"
               "live_classes,pooled_objects,unpooled_objects,requested,pooled_requested,unpooled_requested,"
               "live_block,pooled_block,unpooled_block,fragmentation_bytes,fragmentation_rate,outstanding,"
               "peak,chunk_count,chunk_bytes,upstream_calls,upstream_frees,total_upstream_bytes,utilization\n";
    for(auto w:memory_workloads)
        for(size_t n:{16,64,256,1024,4096,16384})
            if(!smoke || n==16) measure({"Batch",w,n});
    for(string w:{"MixedAlignment","MixedBypass"})
        for(size_t n:{256,4096})
            if(!smoke || n==256) measure({"Churn",w,n});
}
