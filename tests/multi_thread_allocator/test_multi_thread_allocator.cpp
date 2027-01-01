#include "tracking_resource.hpp"

#include <mycppallocator/multi_thread_allocator.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <iterator>
#include <latch>
#include <memory_resource>
#include <new>
#include <random>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace
{

using mycppallocator::MultiThreadAllocator;
using test_support::TrackingResource;
using test_support::check_released;

static_assert(!std::is_copy_constructible_v<MultiThreadAllocator>);
static_assert(!std::is_copy_assignable_v<MultiThreadAllocator>);
static_assert(!std::is_move_constructible_v<MultiThreadAllocator>);
static_assert(!std::is_move_assignable_v<MultiThreadAllocator>);
static_assert(noexcept(std::declval<MultiThreadAllocator&>().deallocate(nullptr,0)));
static_assert(noexcept(std::declval<MultiThreadAllocator&>().release()));

constexpr std::size_t worker_count=4;

// Start together, join everyone, then propagate worker exceptions to Catch2.
template<typename Task>
void run_workers(Task task)
{
    std::latch ready(worker_count),start(1);
    bool cancelled=false;
    std::array<std::future<void>,worker_count> workers;
    try
    {
        for(std::size_t i=0;i<worker_count;++i)
        {
            workers[i]=std::async(std::launch::async,[&,i]{
                ready.count_down();
                start.wait();
                if(!cancelled)
                {
                    task(i);
                }
            });
        }
    }
    catch(...)
    {
        // A failed launch must not strand earlier workers at a rendezvous.
        cancelled=true;
        start.count_down();
        throw;
    }
    ready.wait();
    start.count_down();
    for(auto& worker:workers)
    {
        worker.wait();
    }
    for(auto& worker:workers)
    {
        worker.get();
    }
}

struct Request
{
    std::size_t bytes,alignment;
};

struct Block
{
    std::byte* data;
    Request request;
    std::byte pattern;
};

Block allocate_block(MultiThreadAllocator& allocator,Request request,std::size_t id)
{
    auto* data=static_cast<std::byte*>(allocator.allocate(request.bytes,request.alignment));
    if(data==nullptr || reinterpret_cast<std::uintptr_t>(data)%request.alignment!=0)
    {
        throw std::runtime_error("Null or misaligned allocation");
    }
    const auto pattern=static_cast<std::byte>(id%256);
    std::fill_n(data,request.bytes,pattern);
    return {data,request,pattern};
}

void verify_and_return(MultiThreadAllocator& allocator,const Block& block)
{
    if(!std::all_of(block.data,block.data+block.request.bytes,
                    [&](std::byte b){return b==block.pattern;}))
    {
        throw std::runtime_error("Live block contents changed");
    }
    allocator.deallocate(block.data,block.request.bytes,block.request.alignment);
}

constexpr std::size_t batch_size=256;
using Batch=std::array<Request,batch_size>;

void check_concurrent_batch(const Batch& requests)
{
    MultiThreadAllocator allocator;
    std::array<Block,batch_size> blocks{};
    run_workers([&](std::size_t worker){
        for(auto i=worker;i<blocks.size();i+=worker_count)
        {
            blocks[i]=allocate_block(allocator,requests[i],i);
        }
    });

    // Every block is still live here. Ignore addresses after their return.
    auto address=[](const Block& block){return reinterpret_cast<std::uintptr_t>(block.data);};
    std::ranges::sort(blocks,{},address);
    for(std::size_t i=1;i<blocks.size();++i)
    {
        CAPTURE(i);
        REQUIRE(address(blocks[i])-address(blocks[i-1])>=
                std::max(blocks[i-1].request.bytes,std::size_t{1}));
    }

    run_workers([&](std::size_t worker){
        for(auto i=worker;i<blocks.size();i+=worker_count)
        {
            verify_and_return(allocator,blocks[i]);
        }
    });
}

TEST_CASE("MultiThreadAllocator supports default and borrowed storage",
          "[multi_thread_allocator][interface]")
{
    MultiThreadAllocator allocator;
    auto* data=allocator.allocate(17);
    REQUIRE(data!=nullptr);
    CHECK(reinterpret_cast<std::uintptr_t>(data)%alignof(std::max_align_t)==0);
    allocator.deallocate(data,17);

    TrackingResource upstream;
    {
        MultiThreadAllocator custom(upstream);
        custom.deallocate(nullptr,0);
        custom.deallocate(nullptr,1024,128);
        REQUIRE(upstream.allocate_calls==0);
        auto* large=custom.allocate(513);
        REQUIRE(upstream.owns(large,513,alignof(std::max_align_t)));
        custom.deallocate(nullptr,513);
        CHECK(upstream.deallocate_calls==0);
        custom.deallocate(large,513);
    }
    check_released(upstream,1);
}

TEST_CASE("MultiThreadAllocator preserves size and alignment boundaries",
          "[multi_thread_allocator][routing]")
{
    constexpr Request requests[]={
        {0,1},{8,2},{9,4},{24,8},{63,16},{64,64},{65,8},{128,32},{129,8},
        {256,64},{257,8},{511,16},{512,64},{513,8},{32,128},{0,256}
    };
    for(auto request:requests)
    {
        CAPTURE(request.bytes,request.alignment);
        TrackingResource upstream;
        MultiThreadAllocator allocator(upstream);
        const auto block=allocate_block(allocator,request,42);
        const bool pooled=request.bytes<=512 && request.alignment<=64;
        if(pooled)
        {
            CHECK(upstream.outstanding_bytes==(request.bytes<=256?4096:8192));
        }
        else
        {
            CHECK(upstream.owns(block.data,std::max(request.bytes,std::size_t{1}),request.alignment));
        }
        verify_and_return(allocator,block);
        CHECK(upstream.outstanding_allocations==(pooled?1u:0u));
        allocator.release();
        check_released(upstream,1);
    }
}

TEST_CASE("MultiThreadAllocator shares a single size class across workers",
          "[multi_thread_allocator][concurrent][pooled]")
{
    Batch requests;
    requests.fill({64,64});
    check_concurrent_batch(requests);
}

TEST_CASE("MultiThreadAllocator preserves a seeded mix of pooled requests",
          "[multi_thread_allocator][concurrent][mixed]")
{
    std::mt19937 random(42);
    Batch requests;
    for(auto& request:requests)
    {
        request={1+random()%512,std::size_t{1}<<(random()%7)};
    }
    check_concurrent_batch(requests);
}

TEST_CASE("MultiThreadAllocator transfers pooled and unpooled blocks around a worker ring",
          "[multi_thread_allocator][concurrent][handoff]")
{
    TrackingResource upstream;
    MultiThreadAllocator allocator(upstream);
    constexpr std::array<Request,worker_count> requests{{{64,8},{513,16},{512,64},{32,128}}};
    std::array<Block,worker_count> outgoing{};
    std::latch published(worker_count);
    run_workers([&](std::size_t worker){
        try
        {
            outgoing[worker]=allocate_block(allocator,requests[worker],worker+1);
        }
        catch(...)
        {
            published.count_down();
            throw;
        }
        published.arrive_and_wait();
        const auto& incoming=outgoing[(worker+1)%worker_count];
        if(incoming.data!=nullptr)
        {
            verify_and_return(allocator,incoming);
        }
    });
    // Both unpooled requests were returned by their consumers before release.
    CHECK(upstream.deallocate_calls==2);
    CHECK(upstream.outstanding_allocations==2);
    allocator.release();
    check_released(upstream,4);
}

TEST_CASE("MultiThreadAllocator accepts returns after the allocating thread exits",
          "[multi_thread_allocator][concurrent][handoff]")
{
    TrackingResource upstream;
    MultiThreadAllocator allocator(upstream);
    auto producer=std::async(std::launch::async,[&]{
        return allocate_block(allocator,{512,64},123);
    });
    const auto block=producer.get();
    const auto address=reinterpret_cast<std::uintptr_t>(block.data);
    verify_and_return(allocator,block);
    const auto reused=allocate_block(allocator,block.request,124);
    CHECK(reinterpret_cast<std::uintptr_t>(reused.data)==address);
    verify_and_return(allocator,reused);
    allocator.release();
    check_released(upstream,1);
}

TEST_CASE("MultiThreadAllocator preserves concurrent large and over-aligned allocations",
          "[multi_thread_allocator][concurrent][unpooled]")
{
    constexpr Request sizes[]={{4096,16},{32,128},{513,8},{0,256},{64,64}};
    Batch requests;
    for(std::size_t i=0;i<requests.size();++i)
    {
        requests[i]=sizes[i%std::size(sizes)];
    }
    check_concurrent_batch(requests);
}

TEST_CASE("MultiThreadAllocator survives concurrent seeded replacements",
          "[multi_thread_allocator][concurrent][stress]")
{
    MultiThreadAllocator allocator;
    run_workers([&](std::size_t worker){
        std::mt19937 random(0xA110CA7Eu+worker);
        std::array<Block,16> live{};
        for(std::size_t step=0;step<4096;++step)
        {
            auto& slot=live[random()%live.size()];
            if(slot.data!=nullptr)
            {
                verify_and_return(allocator,slot);
            }
            const Request request{random()%577,std::size_t{1}<<(random()%8)};
            slot=allocate_block(allocator,request,step*worker_count+worker);
        }
        for(const auto& slot:live)
        {
            if(slot.data!=nullptr)
            {
                verify_and_return(allocator,slot);
            }
        }
    });
}

TEST_CASE("MultiThreadAllocator releases quiescent storage and supports reuse",
          "[multi_thread_allocator][concurrent][release]")
{
    TrackingResource upstream;
    {
        MultiThreadAllocator allocator(upstream);
        auto populate=[&](std::size_t worker){
            allocate_block(allocator,{64,8},worker);
            allocate_block(allocator,{1024,16},worker);
        };
        run_workers(populate);
        REQUIRE(upstream.outstanding_allocations==1+worker_count);
        allocator.release();
        check_released(upstream,1+worker_count);
        allocator.release();
        check_released(upstream,1+worker_count);
        run_workers(populate);
        REQUIRE(upstream.outstanding_allocations==1+worker_count);
    }
    check_released(upstream,2*(1+worker_count));
}

TEST_CASE("MultiThreadAllocator instances manage separate upstreams concurrently",
          "[multi_thread_allocator][concurrent][instances]")
{
    TrackingResource left,right;
    MultiThreadAllocator first(left),second(right);
    std::array<Block,worker_count> blocks{};
    run_workers([&](std::size_t worker){
        auto& allocator=worker%2==0?first:second;
        blocks[worker]=allocate_block(allocator,{1024,32},worker);
    });
    for(std::size_t i=0;i<blocks.size();++i)
    {
        const auto& owner=i%2==0?left:right;
        REQUIRE(owner.owns(blocks[i].data,1024,32));
    }
    first.release();
    check_released(left,worker_count/2);
    for(std::size_t i=1;i<blocks.size();i+=2)
    {
        verify_and_return(second,blocks[i]);
    }
    check_released(right,worker_count/2);
}

TEST_CASE("MultiThreadAllocator makes progress while another instance waits in its upstream",
          "[multi_thread_allocator][concurrent][instances]")
{
    // Pause exactly one upstream request. Bound the wait if a shared lock regresses.
    struct PausedResource final:std::pmr::memory_resource
    {
        std::promise<void> entered,resume;

        void* do_allocate(std::size_t bytes,std::size_t alignment) override
        {
            auto gate=resume.get_future();
            entered.set_value();
            if(gate.wait_for(std::chrono::seconds(10))!=std::future_status::ready)
            {
                throw std::runtime_error("Timed out waiting for the independent allocator");
            }
            return std::pmr::new_delete_resource()->allocate(bytes,alignment);
        }

        void do_deallocate(void* ptr,std::size_t bytes,std::size_t alignment) noexcept override
        {
            std::pmr::new_delete_resource()->deallocate(ptr,bytes,alignment);
        }

        bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
        {
            return this==&other;
        }
    };

    PausedResource upstream;
    MultiThreadAllocator first(upstream),second;
    auto entered=upstream.entered.get_future();
    auto pending=std::async(std::launch::async,[&]{
        return allocate_block(first,{64,8},1);
    });
    REQUIRE(entered.wait_for(std::chrono::seconds(10))==std::future_status::ready);
    verify_and_return(second,allocate_block(second,{64,8},2));
    upstream.resume.set_value();
    verify_and_return(first,pending.get());
}

TEST_CASE("MultiThreadAllocator unlocks after pooled and unpooled upstream failures",
          "[multi_thread_allocator][concurrent][failure]")
{
    TrackingResource upstream;
    MultiThreadAllocator allocator(upstream);
    const auto survivor=allocate_block(allocator,{32,8},42);
    for(const auto request:{Request{512,64},Request{1024,128}})
    {
        CAPTURE(request.bytes,request.alignment);
        auto attempt=[&](std::size_t worker){
            const auto block=allocate_block(allocator,request,worker);
            verify_and_return(allocator,block);
        };
        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(run_workers(attempt),std::bad_alloc);
        attempt(worker_count);
    }
    verify_and_return(allocator,survivor);
    allocator.release();
    CHECK(upstream.allocate_calls==upstream.successful_allocations+2);
    check_released(upstream,2+worker_count);
}

}
