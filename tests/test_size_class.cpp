#include <mycppallocator/detail/size_class.hpp>
#include <mycppallocator/fixed_block_pool.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>

namespace sc=mycppallocator::detail;

static_assert(sc::step==8 && sc::count==64 && sc::max_size==512 && sc::max_alignment==64);
static_assert(sc::index(0,1)==0 && sc::index(512,64)==63);
static_assert(sc::index(SIZE_MAX,8)==sc::count);
static_assert(sc::pool_alignment(63)==64 && sc::block_size(63)==512);

TEST_CASE("Size class layouts preserve the fixed pool stride","[size_class]")
{
    for(std::size_t i=0;i<64;++i)
    {
        const auto size=sc::block_size(i);
        const auto alignment=sc::pool_alignment(i);
        CAPTURE(i,size,alignment);
        REQUIRE(size==(i+1)*8);
        REQUIRE(sc::index(size,1)==i);
        REQUIRE(sc::index(size,alignment)==i);
        REQUIRE(std::has_single_bit(alignment));
        REQUIRE(alignment>=8);
        REQUIRE(alignment<=64);
        REQUIRE(size%alignment==0);
        REQUIRE((alignment==64 || size%(2*alignment)!=0));

    }
}

TEST_CASE("Every pooled request selects the first compatible size class","[size_class]")
{
    for(std::size_t bytes=0;bytes<=512;++bytes)
    {
        REQUIRE(sc::index(bytes)==sc::index(bytes,alignof(std::max_align_t)));
        for(std::size_t alignment=1;alignment<=64;alignment*=2)
        {
            // Independent reference: scan positive multiples of 8 for divisibility.
            std::size_t expected=8;
            while(expected<bytes || expected%alignment!=0)
            {
                expected+=8;
            }
            const auto i=sc::index(bytes,alignment);
            CAPTURE(bytes,alignment,i,expected);
            REQUIRE(i<sc::count);
            REQUIRE(sc::block_size(i)==expected);
            REQUIRE(sc::pool_alignment(i)%alignment==0);
        }
    }
}

TEST_CASE("Oversized and over-aligned requests bypass size classes","[size_class]")
{
    constexpr auto high_bit=std::size_t{1}<<(std::numeric_limits<std::size_t>::digits-1);
    for(auto bytes:{std::size_t{513},SIZE_MAX-1,SIZE_MAX})
    {
        for(std::size_t alignment=1;alignment<=64;alignment*=2)
        {
            REQUIRE(sc::index(bytes,alignment)==sc::count);
        }
    }
    for(auto alignment:{std::size_t{128},high_bit})
    {
        for(std::size_t bytes=0;bytes<=512;++bytes)
        {
            REQUIRE(sc::index(bytes,alignment)==sc::count);
        }
        REQUIRE(sc::index(SIZE_MAX,alignment)==sc::count);
    }
}
