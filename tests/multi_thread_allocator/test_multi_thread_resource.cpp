#include "tracking_resource.hpp"

#include <mycppallocator/multi_thread_resource.hpp>
#include <mycppallocator/size_class_resource.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <future>
#include <latch>
#include <list>
#include <memory_resource>
#include <new>
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{

using mycppallocator::MultiThreadResource;
using test_support::TrackingResource;
using test_support::check_released;
using PmrVector=std::pmr::vector<std::uint64_t>;

static_assert(std::is_base_of_v<std::pmr::memory_resource,MultiThreadResource>);
static_assert(std::is_final_v<MultiThreadResource>);
static_assert(std::is_default_constructible_v<MultiThreadResource>);
static_assert(!std::is_copy_constructible_v<MultiThreadResource>);
static_assert(!std::is_copy_assignable_v<MultiThreadResource>);
static_assert(!std::is_move_constructible_v<MultiThreadResource>);
static_assert(!std::is_move_assignable_v<MultiThreadResource>);
static_assert(noexcept(std::declval<MultiThreadResource&>().release()));

std::size_t buffer_bytes(const PmrVector& values)
{
    return values.capacity()*sizeof(PmrVector::value_type);
}

bool matches_sequence(const PmrVector& values,std::uint64_t first)
{
    for(auto value:values)
    {
        if(value!=first++)
        {
            return false;
        }
    }
    return true;
}

TEST_CASE("MultiThreadResource supports default construction and a borrowed upstream",
          "[multi_thread_allocator][pmr]")
{
    MultiThreadResource resource;
    std::pmr::memory_resource* base=&resource;
    void* small=base->allocate(24);
    REQUIRE(small!=nullptr);
    CHECK(reinterpret_cast<std::uintptr_t>(small)%alignof(std::max_align_t)==0);
    base->deallocate(small,24);

    TrackingResource upstream;
    {
        MultiThreadResource custom(upstream);
        CHECK(upstream.allocate_calls==0);
        base=&custom;
        void* large=base->allocate(1024);
        REQUIRE(upstream.owns(large,1024,alignof(std::max_align_t)));
        base->deallocate(large,1024);
    }
    check_released(upstream,1);
}

TEST_CASE("MultiThreadResource forwards PMR sizes and alignments across the pooled boundary",
          "[multi_thread_allocator][pmr]")
{
    struct Request
    {
        std::size_t bytes,alignment;
        bool pooled;
    };
    constexpr Request requests[]={
        {0,1,true},{24,4,true},{65,16,true},{512,64,true},
        {513,8,false},{32,128,false},{0,256,false}
    };
    for(const auto [bytes,alignment,pooled]:requests)
    {
        CAPTURE(bytes,alignment);
        TrackingResource upstream;
        MultiThreadResource resource(upstream);
        std::pmr::memory_resource* base=&resource;
        void* ptr=base->allocate(bytes,alignment);
        REQUIRE(ptr!=nullptr);
        CHECK(reinterpret_cast<std::uintptr_t>(ptr)%alignment==0);
        REQUIRE(upstream.successful_allocations==1);
        if(pooled)
        {
            CHECK(upstream.outstanding_bytes==(bytes<=256?4096:8192));
        }
        else
        {
            CHECK(upstream.owns(ptr,bytes==0?1:bytes,alignment));
        }
        base->deallocate(ptr,bytes,alignment);
        CHECK(upstream.outstanding_allocations==(pooled?1u:0u));
        resource.release();
        check_released(upstream,1);
    }
}

TEST_CASE("MultiThreadResource supports typed allocation through polymorphic_allocator",
          "[multi_thread_allocator][pmr]")
{
    struct alignas(128) Payload
    {
        int value=42;
    };
    TrackingResource upstream;
    MultiThreadResource resource(upstream);
    std::pmr::polymorphic_allocator<Payload> allocator(&resource);
    auto* object=allocator.new_object<Payload>();
    REQUIRE(upstream.owns(object,sizeof(Payload),alignof(Payload)));
    CHECK(reinterpret_cast<std::uintptr_t>(object)%alignof(Payload)==0);
    CHECK(object->value==42);
    allocator.delete_object(object);
    check_released(upstream,1);
}

TEST_CASE("MultiThreadResource compares by identity through resources and allocators",
          "[multi_thread_allocator][pmr]")
{
    TrackingResource upstream;
    MultiThreadResource first(upstream),same_upstream(upstream),other;
    mycppallocator::SizeClassResource single_threaded(upstream);
    CHECK(first.is_equal(first));
    const std::pmr::polymorphic_allocator<int> allocator(&first),same(&first);
    CHECK(allocator==same);

    std::pmr::memory_resource* resources[]={
        &same_upstream,&other,&upstream,&single_threaded,
        std::pmr::new_delete_resource(),std::pmr::null_memory_resource()
    };
    for(auto* candidate:resources)
    {
        CAPTURE(candidate);
        const std::pmr::polymorphic_allocator<int> different(candidate);
        CHECK_FALSE(first.is_equal(*candidate));
        CHECK_FALSE(candidate->is_equal(first));
        CHECK_FALSE(allocator==different);
        CHECK_FALSE(different==allocator);
    }
}

TEST_CASE("MultiThreadResource releases storage after clients finish and can be reused",
          "[multi_thread_allocator][pmr]")
{
    TrackingResource upstream;
    {
        MultiThreadResource resource(upstream);
        std::pmr::memory_resource* base=&resource;
        {
            PmrVector values(8,42,&resource);
            REQUIRE(upstream.outstanding_allocations==1);
        }
        CHECK(upstream.outstanding_allocations==1);
        CHECK(upstream.deallocate_calls==0);
        // Leave raw storage for release to reclaim along with the retained page.
        REQUIRE(base->allocate(1024,16)!=nullptr);
        CHECK(upstream.outstanding_allocations==2);
        resource.release();
        check_released(upstream,2);
        resource.release();
        check_released(upstream,2);

        void* small=base->allocate(64,64);
        REQUIRE(small!=nullptr);
        base->deallocate(small,64,64);
        REQUIRE(upstream.owns(base->allocate(1024,128),1024,128));
        CHECK(upstream.outstanding_allocations==2);
    }
    check_released(upstream,4);
}

TEST_CASE("MultiThreadResource supports vector list and unordered_map",
          "[multi_thread_allocator][pmr]")
{
    TrackingResource upstream;
    MultiThreadResource resource(upstream);

    SECTION("Vector grows across the pooled limit and erases from its buffer")
    {
        PmrVector values(&resource);
        values.reserve(8);
        const auto initial_bytes=buffer_bytes(values);
        REQUIRE(initial_bytes<=512);
        CHECK(upstream.outstanding_bytes==4096);
        for(std::uint64_t i=0;i<160;++i)
        {
            values.push_back(i);
        }
        REQUIRE(values.size()==160);
        REQUIRE(buffer_bytes(values)>512);
        CHECK(values.get_allocator().resource()==&resource);
        CHECK(upstream.owns(values.data(),buffer_bytes(values),alignof(PmrVector::value_type)));
        CHECK(matches_sequence(values,0));
        values.erase(values.begin()+3);
        REQUIRE(values.size()==159);
        CHECK(values[3]==4);
        CHECK(values.back()==159);
    }

    SECTION("List inserts traverses and removes nodes")
    {
        std::pmr::list<int> values(&resource);
        for(int i=0;i<64;++i)
        {
            values.push_back(i);
        }
        CHECK(values.get_allocator().resource()==&resource);
        CHECK(values.remove_if([](int value){return value%2==0;})==32);
        REQUIRE(values.size()==32);
        int expected=1;
        for(auto value:values)
        {
            CHECK(value==expected);
            expected+=2;
        }
    }

    SECTION("Unordered map keeps its entries across rehash and erase")
    {
        std::pmr::unordered_map<int,int> values(&resource);
        for(int i=0;i<64;++i)
        {
            values.emplace(i,i*i);
        }
        const auto buckets=values.bucket_count();
        values.rehash(2*buckets);
        CHECK(values.bucket_count()>buckets);
        CHECK(values.get_allocator().resource()==&resource);
        CHECK(values.erase(5)==1);
        CHECK_FALSE(values.contains(5));
        REQUIRE(values.size()==63);
        for(const auto& [key,value]:values)
        {
            REQUIRE(key>=0);
            REQUIRE(key<64);
            CHECK(value==key*key);
        }
    }

    REQUIRE(upstream.successful_allocations>0);
    resource.release();
    check_released(upstream,upstream.successful_allocations);
}

TEST_CASE("MultiThreadResource shares one resource across independent worker containers",
          "[multi_thread_allocator][pmr][concurrent]")
{
    MultiThreadResource resource;
    constexpr std::size_t worker_count=4;
    std::latch ready(worker_count);
    std::array<std::future<void>,worker_count> workers;
    // If a launch fails, destroying the promise wakes workers before their futures join.
    std::promise<void> start;
    const auto gate=start.get_future().share();
    for(std::size_t worker=0;worker<worker_count;++worker)
    {
        workers[worker]=std::async(std::launch::async,[&resource,&ready,gate,worker]{
            ready.count_down();
            gate.get();
            constexpr std::size_t rounds=16,items=160;
            for(std::size_t round=0;round<rounds;++round)
            {
                const auto first=(worker*rounds+round)*items;
                PmrVector values(&resource);
                for(std::size_t i=0;i<items;++i)
                {
                    values.push_back(first+i);
                }
                if(values.get_allocator().resource()!=&resource ||
                   values.size()!=items || !matches_sequence(values,first))
                {
                    throw std::runtime_error("Worker vector lost its resource or values");
                }
            }
        });
    }
    ready.wait();
    start.set_value();
    for(auto& worker:workers)
    {
        worker.get();
    }
    resource.release();
}

TEST_CASE("MultiThreadResource moves original vector buffers to a consumer thread",
          "[multi_thread_allocator][pmr][concurrent]")
{
    struct Handoff
    {
        const PmrVector::value_type* address;
        std::pmr::memory_resource* resource;
        PmrVector values;
    };
    using BufferInfo=std::pair<std::uintptr_t,std::size_t>;

    for(const auto count:{std::size_t{16},std::size_t{128}})
    {
        CAPTURE(count);
        TrackingResource upstream;
        MultiThreadResource resource(upstream);
        // Destroy the promise before joining the consumer if the producer fails to launch.
        std::future<BufferInfo> consumer;
        std::promise<Handoff> handoff;
        consumer=std::async(std::launch::async,
            [&resource,count](std::future<Handoff> incoming){
                const auto received=incoming.get();
                const auto& values=received.values;
                if(received.resource!=&resource ||
                   values.get_allocator().resource()!=received.resource ||
                   values.data()!=received.address ||
                   values.size()!=count || !matches_sequence(values,42))
                {
                    throw std::runtime_error("Consumer did not receive the original vector buffer");
                }
                return BufferInfo{reinterpret_cast<std::uintptr_t>(values.data()),buffer_bytes(values)};
            },handoff.get_future());
        // The producer's promise parameter abandons the handoff if construction throws.
        auto producer=std::async(std::launch::async,
            [&resource,count](std::promise<Handoff> outgoing){
                PmrVector values(count,&resource);
                std::iota(values.begin(),values.end(),std::uint64_t{42});
                outgoing.set_value({values.data(),values.get_allocator().resource(),std::move(values)});
            },std::move(handoff));

        producer.get();
        const auto [address,bytes]=consumer.get();
        REQUIRE(upstream.successful_allocations==1);
        const bool pooled=count*sizeof(PmrVector::value_type)<=512;
        REQUIRE((bytes<=512)==pooled);
        if(pooled)
        {
            CHECK(upstream.outstanding_allocations==1);
            CHECK(upstream.deallocate_calls==0);
            auto* reused=resource.allocate(bytes,alignof(PmrVector::value_type));
            CHECK(reinterpret_cast<std::uintptr_t>(reused)==address);
            resource.deallocate(reused,bytes,alignof(PmrVector::value_type));
            CHECK(upstream.allocate_calls==1);
        }
        else
        {
            CHECK(upstream.outstanding_allocations==0);
            CHECK(upstream.deallocate_calls==1);
        }
        resource.release();
        check_released(upstream,1);
    }
}

TEST_CASE("MultiThreadResource vector move assignment preserves the destination resource",
          "[multi_thread_allocator][pmr]")
{
    TrackingResource source_upstream,target_upstream;
    MultiThreadResource from(source_upstream),to(target_upstream);
    {
        PmrVector source(256,&from),target(&to);
        std::iota(source.begin(),source.end(),std::uint64_t{42});
        constexpr auto alignment=alignof(PmrVector::value_type);
        REQUIRE(source_upstream.owns(source.data(),buffer_bytes(source),alignment));

        target=std::move(source);
        REQUIRE(target.get_allocator().resource()==&to);
        REQUIRE(target.size()==256);
        CHECK(matches_sequence(target,42));
        CHECK(target_upstream.owns(target.data(),buffer_bytes(target),alignment));
        CHECK_FALSE(source_upstream.owns(target.data(),buffer_bytes(target),alignment));
    }
    check_released(source_upstream,source_upstream.successful_allocations);
    check_released(target_upstream,target_upstream.successful_allocations);
}

TEST_CASE("MultiThreadResource propagates upstream failures and remains usable",
          "[multi_thread_allocator][pmr]")
{
    TrackingResource upstream;
    MultiThreadResource resource(upstream);
    std::pmr::memory_resource* base=&resource;
    {
        PmrVector survivor(8,&resource);
        std::iota(survivor.begin(),survivor.end(),std::uint64_t{42});
        constexpr std::pair<std::size_t,std::size_t> requests[]={{512,64},{1024,128}};
        for(const auto [bytes,alignment]:requests)
        {
            CAPTURE(bytes,alignment);
            const auto live=upstream.outstanding_allocations;
            upstream.fail_next_allocation();
            REQUIRE_THROWS_AS(base->allocate(bytes,alignment),std::bad_alloc);
            CHECK(upstream.outstanding_allocations==live);

            void* storage=base->allocate(bytes,alignment);
            REQUIRE(storage!=nullptr);
            CHECK(reinterpret_cast<std::uintptr_t>(storage)%alignment==0);
            base->deallocate(storage,bytes,alignment);
            CHECK(matches_sequence(survivor,42));
        }
    }
    resource.release();
    CHECK(upstream.allocate_calls==5);
    check_released(upstream,3);
}

}
