#include "tracking_resource.hpp"

#include <mycppallocator/size_class_allocator.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <new>

namespace
{

using mycppallocator::SizeClassAllocator;
using test_support::TrackingResource;
using test_support::check_released;

// Derive the expected layout independently of the allocator's mapping helpers.
std::size_t class_size(std::size_t bytes,std::size_t alignment)
{
    std::size_t size=8;
    while(size<bytes || size%alignment!=0)
    {
        size+=8;
    }
    return size;
}

std::size_t class_alignment(std::size_t size)
{
    std::size_t alignment=64;
    while(size%alignment!=0)
    {
        alignment/=2;
    }
    return alignment;
}

std::size_t capacity(std::size_t size)
{
    return std::max(std::size_t{16},4096/size);
}

TEST_CASE("SizeClassAllocator routes every pooled size and alignment","[size_class_allocator]")
{
    for(std::size_t alignment=1;alignment<=64;alignment*=2)
    {
        for(std::size_t bytes=0;bytes<=512;++bytes)
        {
            const auto size=class_size(bytes,alignment);
            CAPTURE(bytes,alignment,size);
            TrackingResource upstream;
            {
                SizeClassAllocator allocator(upstream);
                auto* p=static_cast<std::byte*>(allocator.allocate(bytes,alignment));
                REQUIRE(p!=nullptr);
                REQUIRE(reinterpret_cast<std::uintptr_t>(p)%alignment==0);
                REQUIRE(upstream.owns(p,capacity(size)*size,class_alignment(size)));
                std::fill_n(p,bytes,std::byte{0x5a});
                allocator.deallocate(p,bytes,alignment);

                // A canonical request must consume the block just returned.
                void* reused=allocator.allocate(size,1);
                REQUIRE(reused==p);
                allocator.deallocate(reused,size,1);
                REQUIRE(upstream.allocate_calls==1);
            }
            check_released(upstream,1);
        }
    }
}

TEST_CASE("SizeClassAllocator grows at each class capacity and preserves live blocks","[size_class_allocator]")
{
    for(std::size_t size=8;size<=512;size+=8)
    {
        const auto n=capacity(size);
        CAPTURE(size,n);
        TrackingResource upstream;
        {
            SizeClassAllocator allocator(upstream);
            std::array<std::byte*,513> blocks{};
            for(std::size_t i=0;i<=n;++i)
            {
                auto* p=static_cast<std::byte*>(allocator.allocate(size,1));
                REQUIRE(p!=nullptr);
                blocks[i]=p;
                if(i==0 || i==n)
                {
                    REQUIRE(upstream.owns(p,n*size,class_alignment(size)));
                }
                else
                {
                    REQUIRE(p==blocks[0]+i*size);
                }
                REQUIRE(upstream.allocate_calls==(i<n?1u:2u));
                std::fill_n(p,size,static_cast<std::byte>(i%251));
            }
            REQUIRE(upstream.outstanding_bytes==2*n*size);
            for(std::size_t i=0;i<=n;++i)
            {
                const auto value=static_cast<std::byte>(i%251);
                REQUIRE(std::all_of(blocks[i],blocks[i]+size,
                                    [value](std::byte b){return b==value;}));
                allocator.deallocate(blocks[i],size,1);
            }
            CHECK(upstream.deallocate_calls==0);
        }
        check_released(upstream,2);
    }
}

TEST_CASE("SizeClassAllocator keeps LIFO reuse local to each class","[size_class_allocator]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        void* a=allocator.allocate(17,8);
        void* b=allocator.allocate(24,1);
        REQUIRE(a!=b);
        allocator.deallocate(a,17,8);
        allocator.deallocate(b,24,1);

        void* other=allocator.allocate(17,16);
        REQUIRE(other!=a);
        REQUIRE(other!=b);
        REQUIRE(upstream.owns(other,4096,32));
        allocator.deallocate(other,17,16);

        void* first=allocator.allocate(19,4);
        void* second=allocator.allocate(23,8);
        REQUIRE(first==b);
        REQUIRE(second==a);
        void* third=allocator.allocate(32,1);
        REQUIRE(third==other);
        CHECK(upstream.allocate_calls==2);
        allocator.deallocate(first,19,4);
        allocator.deallocate(second,23,8);
        allocator.deallocate(third,32,1);
    }
    check_released(upstream,2);
}

TEST_CASE("SizeClassAllocator uses max_align_t by default and ignores null returns","[size_class_allocator]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        allocator.deallocate(nullptr,0);
        allocator.deallocate(nullptr,SIZE_MAX,128);
        REQUIRE(upstream.allocate_calls==0);
        constexpr auto alignment=alignof(std::max_align_t);
        const auto size=class_size(1,alignment);
        void* p=allocator.allocate(1);
        REQUIRE(upstream.owns(p,capacity(size)*size,class_alignment(size)));
        REQUIRE(reinterpret_cast<std::uintptr_t>(p)%alignment==0);
        allocator.deallocate(p,1);
        allocator.deallocate(nullptr,1);
        void* reused=allocator.allocate(1,alignment);
        REQUIRE(reused==p);
        allocator.deallocate(reused,1,alignment);
        CHECK(upstream.allocate_calls==1);
    }
    check_released(upstream,1);
}

TEST_CASE("SizeClassAllocator recovers from first and fifth chunk failures","[size_class_allocator]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(allocator.allocate(512,64),std::bad_alloc);
        REQUIRE(upstream.allocate_calls==1);
        REQUIRE(upstream.outstanding_bytes==0);

        // Four full chunks exhaust the inline descriptor storage.
        std::array<std::byte*,64> live{};
        for(std::size_t i=0;i<live.size();++i)
        {
            live[i]=static_cast<std::byte*>(allocator.allocate(512,64));
            REQUIRE(live[i]!=nullptr);
            live[i][511]=static_cast<std::byte>(i);
        }
        REQUIRE(upstream.outstanding_allocations==4);
        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(allocator.allocate(512,64),std::bad_alloc);
        REQUIRE(upstream.allocate_calls==6);
        REQUIRE(upstream.outstanding_bytes==4*8192);
        REQUIRE(upstream.deallocate_calls==0);

        void* next=allocator.allocate(512,64);
        REQUIRE(upstream.owns(next,8192,64));
        REQUIRE(upstream.allocate_calls==7);
        for(std::size_t i=0;i<live.size();++i)
        {
            REQUIRE(live[i][511]==static_cast<std::byte>(i));
            allocator.deallocate(live[i],512,64);
        }
        allocator.deallocate(next,512,64);
    }
    check_released(upstream,5);
}

TEST_CASE("SizeClassAllocator rejects non-pooled requests before contacting upstream","[size_class_allocator]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        REQUIRE_THROWS_AS(allocator.allocate(513,1),std::bad_alloc);
        REQUIRE_THROWS_AS(allocator.allocate(SIZE_MAX),std::bad_alloc);
        REQUIRE_THROWS_AS(allocator.allocate(SIZE_MAX-1,64),std::bad_alloc);
        REQUIRE_THROWS_AS(allocator.allocate(0,128),std::bad_alloc);
        REQUIRE_THROWS_AS(allocator.allocate(512,128),std::bad_alloc);
        CHECK(upstream.allocate_calls==0);
    }
    check_released(upstream,0);
}

}
