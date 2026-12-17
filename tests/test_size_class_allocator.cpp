#include "tracking_resource.hpp"

#include <mycppallocator/size_class_allocator.hpp>
#include <catch2/catch_test_macros.hpp>

#include <type_traits>

using mycppallocator::SizeClassAllocator;

static_assert(!std::is_copy_constructible_v<SizeClassAllocator>);
static_assert(!std::is_copy_assignable_v<SizeClassAllocator>);
static_assert(!std::is_move_constructible_v<SizeClassAllocator>);
static_assert(!std::is_move_assignable_v<SizeClassAllocator>);
static_assert(std::is_nothrow_destructible_v<SizeClassAllocator>);

TEST_CASE("SizeClassAllocator supports default construction and destruction","[size_class_allocator]")
{
    REQUIRE_NOTHROW(SizeClassAllocator{});
}

TEST_CASE("Unused SizeClassAllocator leaves its borrowed resource untouched","[size_class_allocator]")
{
    test_support::TrackingResource upstream;
    upstream.fail_next_allocation();
    {
        SizeClassAllocator allocator(upstream);
        REQUIRE(upstream.allocate_calls==0);
    }
    CHECK(upstream.allocate_calls==0);
    test_support::check_released(upstream,0);
}
