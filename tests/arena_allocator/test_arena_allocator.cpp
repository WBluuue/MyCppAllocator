#include "tracking_resource.hpp"

#include <mycppallocator/arena_allocator.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory_resource>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace
{

using mycppallocator::ArenaAllocator;
using test_support::check_released;
using test_support::TrackingResource;

static_assert(!std::is_copy_constructible_v<ArenaAllocator>);
static_assert(!std::is_copy_assignable_v<ArenaAllocator>);
static_assert(!std::is_move_constructible_v<ArenaAllocator>);
static_assert(!std::is_move_assignable_v<ArenaAllocator>);
static_assert(noexcept(std::declval<ArenaAllocator&>().reset()));
static_assert(noexcept(std::declval<ArenaAllocator&>().release()));

constexpr auto slabSizeLimit = static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max());
static_assert(mycppallocator::detail::grow_arena_slab_size(slabSizeLimit / 2) == slabSizeLimit - 1);
// 第一次饱和及已经饱和时，下一次阈值仍不小于当前普通 Slab 的容量。
static_assert(mycppallocator::detail::grow_arena_slab_size(slabSizeLimit / 2 + 1) == slabSizeLimit);
static_assert(mycppallocator::detail::grow_arena_slab_size(slabSizeLimit) == slabSizeLimit);

class RejectingResource final : public std::pmr::memory_resource
{
private:
    void* do_allocate(std::size_t bytes, std::size_t alignment) override
    {
        ++allocate_calls;
        requested_bytes = bytes;
        requested_alignment = alignment;
        throw std::bad_alloc{};
    }

    void do_deallocate(void*, std::size_t, std::size_t) noexcept override
    {
        ++deallocate_calls;
    }

    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
    {
        return this == &other;
    }

public:
    std::size_t allocate_calls = 0;
    std::size_t deallocate_calls = 0;
    std::size_t requested_bytes = 0;
    std::size_t requested_alignment = 0;
};

}

TEST_CASE("ArenaAllocator leaves upstream untouched until first use", "[arena_allocator]")
{
    TrackingResource resource;
    {
        ArenaAllocator arena(128, resource);
        CHECK(resource.allocate_calls == 0);
    }
    check_released(resource, 0);
}

TEST_CASE("ArenaAllocator can allocate the default slab size with default alignment", "[arena_allocator]")
{
    ArenaAllocator arena;
    auto* storage = arena.allocate(4096);
    REQUIRE(storage != nullptr);
    CHECK(reinterpret_cast<std::uintptr_t>(storage) % alignof(std::max_align_t) == 0);
    CHECK(arena.allocate(1) != nullptr);
}

TEST_CASE("ArenaAllocator bumps by payload and padding for mixed alignments", "[arena_allocator]")
{
    struct Request
    {
        std::size_t bytes;
        std::size_t alignment;
        std::size_t offset;
    };
    // 从 64 字节对齐的 Slab 起点出发，前两次后续请求无需 Padding。
    constexpr std::array requests{Request{2, 64, 0}, Request{3, 2, 2}, Request{4, 1, 5},
                                  Request{5, 8, 16}, Request{3, 16, 32}, Request{7, 32, 64},
                                  Request{9, 64, 128}};
    constexpr std::size_t slabSize = 160;
    TrackingResource resource;
    {
        ArenaAllocator arena(slabSize, resource);
        std::byte* base = nullptr;
        for (std::size_t i = 0; i < requests.size(); ++i)
        {
            const auto& request = requests[i];
            CAPTURE(i, request.bytes, request.alignment, request.offset);
            auto* storage = static_cast<std::byte*>(arena.allocate(request.bytes, request.alignment));
            REQUIRE(storage != nullptr);
            if (i == 0)
            {
                base = storage;
                REQUIRE(resource.owns(base, slabSize, request.alignment));
            }
            REQUIRE(storage == base + request.offset);
            CHECK(reinterpret_cast<std::uintptr_t>(storage) % request.alignment == 0);
            std::fill_n(storage, request.bytes, static_cast<std::byte>(i + 1));
        }

        for (std::size_t i = 0; i < requests.size(); ++i)
        {
            const auto& request = requests[i];
            const auto* storage = base + request.offset;
            const auto marker = static_cast<std::byte>(i + 1);
            CAPTURE(i);
            CHECK(std::all_of(storage, storage + request.bytes,
                              [marker](std::byte value) { return value == marker; }));
        }
        CHECK(resource.allocate_calls == 1);
    }
    check_released(resource, 1);
}

TEST_CASE("ArenaAllocator asks upstream for the first over-aligned slab without rounding its size",
          "[arena_allocator]")
{
    constexpr std::size_t alignment = 128;
    constexpr std::size_t slabSize = alignment + 7;
    TrackingResource resource;
    {
        ArenaAllocator arena(slabSize, resource);
        auto* first = static_cast<std::byte*>(arena.allocate(3, alignment));
        REQUIRE(resource.owns(first, slabSize, alignment));
        auto* second = arena.allocate(7, alignment);
        CHECK(second == first + alignment);
        CHECK(reinterpret_cast<std::uintptr_t>(first) % alignment == 0);
        CHECK(reinterpret_cast<std::uintptr_t>(second) % alignment == 0);
        // 125 字节 Padding 与 7 字节请求恰好耗尽剩余空间。
        CHECK(resource.allocate_calls == 1);
        auto* third = arena.allocate(1, 1);
        CHECK(resource.owns(third, slabSize * 2, 1));
        CHECK(resource.allocate_calls == 2);
    }
    check_released(resource, 2);
}

TEST_CASE("ArenaAllocator keeps its cursor when upstream rejects growth caused by padding",
          "[arena_allocator][exception]")
{
    TrackingResource resource;
    {
        ArenaAllocator arena(15, resource);
        auto* first = static_cast<std::byte*>(arena.allocate(13, 16));
        REQUIRE(first != nullptr);
        first[12] = std::byte{42};
        resource.fail_next_allocation();

        SECTION("the payload fits but padding makes the request too large")
        {
            CHECK_THROWS_AS(arena.allocate(2, 2), std::bad_alloc);
        }
        SECTION("padding alone exceeds the remaining space")
        {
            CHECK_THROWS_AS(arena.allocate(1, 16), std::bad_alloc);
        }

        CHECK(arena.allocate(2, 1) == first + 13);
        CHECK(first[12] == std::byte{42});
        CHECK(resource.allocate_calls == 2);
    }
    check_released(resource, 1);
}

TEST_CASE("ArenaAllocator rejects unrepresentable requests without allocating or advancing",
          "[arena_allocator]")
{
    if constexpr (slabSizeLimit < std::numeric_limits<std::size_t>::max())
    {
        TrackingResource resource;
        ArenaAllocator arena(8, resource);

        auto* first = static_cast<std::byte*>(arena.allocate(1, 8));
        REQUIRE(first != nullptr);
        resource.fail_next_allocation();
        // 超出上限的请求不会调用上游或推进当前游标。
        CHECK_THROWS_AS(arena.allocate(std::numeric_limits<std::size_t>::max(), 8), std::bad_alloc);
        CHECK(arena.allocate(7, 1) == first + 1);
        CHECK(resource.allocate_calls == 1);
    }
}

TEST_CASE("ArenaAllocator validates allocation arguments before requesting a slab", "[arena_allocator]")
{
    TrackingResource resource;
    ArenaAllocator arena(16, resource);
    CHECK_THROWS_AS(arena.allocate(0), std::invalid_argument);
    CHECK_THROWS_AS(arena.allocate(1, 0), std::invalid_argument);
    CHECK_THROWS_AS(arena.allocate(1, 3), std::invalid_argument);
    CHECK_THROWS_AS(arena.allocate(17, 6), std::invalid_argument);
    CHECK(resource.allocate_calls == 0);
}

TEST_CASE("ArenaAllocator checks that slab pointer differences are representable", "[arena_allocator]")
{
    TrackingResource resource;
    CHECK_THROWS_AS(ArenaAllocator(0, resource), std::invalid_argument);
    if constexpr (std::numeric_limits<std::ptrdiff_t>::digits < std::numeric_limits<std::size_t>::digits)
    {
        ArenaAllocator arena(slabSizeLimit, resource);
        CHECK_THROWS_AS(ArenaAllocator(slabSizeLimit + 1, resource), std::length_error);
        CHECK_THROWS_AS(ArenaAllocator(std::numeric_limits<std::size_t>::max(), resource), std::length_error);
    }
    CHECK(resource.allocate_calls == 0);
    check_released(resource, 0);
}

TEST_CASE("ArenaAllocator can retry the first allocation after upstream throws",
          "[arena_allocator][exception]")
{
    TrackingResource resource;
    {
        ArenaAllocator arena(32, resource);
        resource.fail_next_allocation();
        REQUIRE_THROWS_AS(arena.allocate(3, 64), std::bad_alloc);
        CHECK(resource.allocate_calls == 1);
        check_released(resource, 0);

        REQUIRE(arena.allocate(32, 1) != nullptr);
        CHECK(resource.allocate_calls == 2);
        auto* next = arena.allocate(1, 1);
        CHECK(resource.owns(next, 64, 1));
        CHECK(resource.allocate_calls == 3);
    }
    check_released(resource, 2);
}

TEST_CASE("ArenaAllocator doubles slab sizes and preserves storage across metadata growth",
          "[arena_allocator]")
{
    constexpr std::array<std::size_t, 9> sizes{4, 8, 16, 32, 64, 128, 256, 512, 1024};
    constexpr std::array<std::size_t, 9> alignments{1, 2, 8, 16, 32, 64, 128, 8, 1};
    TrackingResource resource;
    {
        ArenaAllocator arena(sizes.front(), resource);
        std::array<std::byte*, sizes.size()> bases{};
        for (std::size_t i = 0; i < sizes.size(); ++i)
        {
            const auto size = sizes[i];
            const auto alignment = alignments[i];
            CAPTURE(i, size, alignment);
            // 用 1 字节触发新 Slab，避免由请求大小掩盖增长策略错误。
            auto* base = static_cast<std::byte*>(arena.allocate(1, alignment));
            REQUIRE(resource.owns(base, size, alignment));
            CHECK(reinterpret_cast<std::uintptr_t>(base) % alignment == 0);
            REQUIRE(arena.allocate(size - 1, 1) == base + 1);
            bases[i] = base;
            base[0] = base[size - 1] = static_cast<std::byte>(i + 1);
            CHECK(resource.allocate_calls == i + 1);
        }

        // 第 5 和第 9 个 Slab 均触发描述符扩容，已发出的字节地址仍然有效。
        for (std::size_t i = 0; i < sizes.size(); ++i)
        {
            CAPTURE(i);
            REQUIRE(resource.owns(bases[i], sizes[i], alignments[i]));
            CHECK(bases[i][0] == static_cast<std::byte>(i + 1));
            CHECK(bases[i][sizes[i] - 1] == static_cast<std::byte>(i + 1));
        }
        CHECK(resource.deallocate_calls == 0);
    }
    check_released(resource, sizes.size());
}

TEST_CASE("ArenaAllocator raises its large allocation threshold as ordinary slabs grow",
          "[arena_allocator]")
{
    TrackingResource resource;
    {
        ArenaAllocator arena(8, resource);
        auto* firstLarge = arena.allocate(9, 1);
        CHECK(resource.owns(firstLarge, 9, 1));
        auto* secondLarge = arena.allocate(13, 16);
        CHECK(resource.owns(secondLarge, 13, 16));
        CHECK(resource.allocate_calls == 2);

        // 恰好等于初始阈值的请求占满首个普通 Slab。
        auto* firstOrdinary = arena.allocate(8, 8);
        CHECK(resource.owns(firstOrdinary, 8, 8));

        // 阈值升至 16 后，之前走独立路径的 9 字节请求使用普通 Slab。
        auto* secondOrdinary = static_cast<std::byte*>(arena.allocate(9, 16));
        REQUIRE(resource.owns(secondOrdinary, 16, 16));
        CHECK(arena.allocate(7, 1) == secondOrdinary + 9);
        CHECK(resource.allocate_calls == 4);
    }
    check_released(resource, 4);
}

TEST_CASE("ArenaAllocator preserves its active ordinary slab across consecutive large requests",
          "[arena_allocator]")
{
    TrackingResource resource;
    {
        ArenaAllocator arena(16, resource);
        auto* ordinary = static_cast<std::byte*>(arena.allocate(3, 8));
        REQUIRE(resource.owns(ordinary, 16, 8));
        ordinary[2] = std::byte{42};

        auto* firstLarge = arena.allocate(33, 128);
        auto* secondLarge = arena.allocate(33, 128);
        CHECK(resource.owns(firstLarge, 33, 128));
        CHECK(resource.owns(secondLarge, 33, 128));
        CHECK(firstLarge != secondLarge);
        CHECK(reinterpret_cast<std::uintptr_t>(firstLarge) % 128 == 0);
        CHECK(reinterpret_cast<std::uintptr_t>(secondLarge) % 128 == 0);

        CHECK(arena.allocate(13, 1) == ordinary + 3);
        CHECK(ordinary[2] == std::byte{42});
        CHECK(resource.allocate_calls == 3);

        auto* secondOrdinary = arena.allocate(32, 1);
        CHECK(resource.owns(secondOrdinary, 32, 1));
        auto* thirdOrdinary = arena.allocate(33, 8);
        CHECK(resource.owns(thirdOrdinary, 64, 8));
        CHECK(resource.allocate_calls == 5);
    }
    check_released(resource, 5);
}

TEST_CASE("ArenaAllocator retains large slab addresses across metadata growth",
          "[arena_allocator]")
{
    constexpr std::size_t largeSize = 33;
    constexpr std::array<std::size_t, 9> alignments{1, 2, 8, 16, 32, 64, 128, 8, 1};
    TrackingResource resource;
    {
        ArenaAllocator arena(8, resource);
        auto* ordinary = static_cast<std::byte*>(arena.allocate(1, 8));
        REQUIRE(resource.owns(ordinary, 8, 8));
        ordinary[0] = std::byte{42};

        std::array<std::byte*, alignments.size()> largeSlabs{};
        for (std::size_t i = 0; i < largeSlabs.size(); ++i)
        {
            const auto alignment = alignments[i];
            CAPTURE(i, alignment);
            auto* storage = static_cast<std::byte*>(arena.allocate(largeSize, alignment));
            REQUIRE(resource.owns(storage, largeSize, alignment));
            CHECK(reinterpret_cast<std::uintptr_t>(storage) % alignment == 0);
            storage[0] = storage[largeSize - 1] = static_cast<std::byte>(i + 1);
            largeSlabs[i] = storage;
        }

        // 第 5 和第 9 个 Large Slab 扩容时，搬迁的是资源描述符。
        for (std::size_t i = 0; i < largeSlabs.size(); ++i)
        {
            CAPTURE(i);
            REQUIRE(resource.owns(largeSlabs[i], largeSize, alignments[i]));
            CHECK(largeSlabs[i][0] == static_cast<std::byte>(i + 1));
            CHECK(largeSlabs[i][largeSize - 1] == static_cast<std::byte>(i + 1));
        }
        CHECK(arena.allocate(7, 1) == ordinary + 1);
        CHECK(ordinary[0] == std::byte{42});
        CHECK(resource.allocate_calls == largeSlabs.size() + 1);
        CHECK(resource.deallocate_calls == 0);
    }
    check_released(resource, alignments.size() + 1);
}

TEST_CASE("ArenaAllocator can retry a large allocation that failed during metadata growth",
          "[arena_allocator][exception]")
{
    constexpr std::size_t largeSize = 17;
    TrackingResource resource;
    {
        ArenaAllocator arena(8, resource);
        auto* ordinary = static_cast<std::byte*>(arena.allocate(1, 8));
        REQUIRE(resource.owns(ordinary, 8, 8));
        ordinary[0] = std::byte{42};

        std::array<std::byte*, 4> largeSlabs{};
        for (std::size_t i = 0; i < largeSlabs.size(); ++i)
        {
            auto* storage = static_cast<std::byte*>(arena.allocate(largeSize, 16));
            REQUIRE(resource.owns(storage, largeSize, 16));
            storage[0] = static_cast<std::byte>(i + 1);
            largeSlabs[i] = storage;
        }

        resource.fail_next_allocation();
        CHECK_THROWS_AS(arena.allocate(largeSize, 128), std::bad_alloc);
        CHECK(resource.allocate_calls == 6);
        CHECK(resource.outstanding_allocations == 5);
        CHECK(resource.deallocate_calls == 0);

        auto* fifth = arena.allocate(largeSize, 128);
        CHECK(resource.owns(fifth, largeSize, 128));
        for (std::size_t i = 0; i < largeSlabs.size(); ++i)
        {
            CAPTURE(i);
            REQUIRE(resource.owns(largeSlabs[i], largeSize, 16));
            CHECK(largeSlabs[i][0] == static_cast<std::byte>(i + 1));
        }
        CHECK(arena.allocate(7, 1) == ordinary + 1);
        CHECK(ordinary[0] == std::byte{42});
        auto* next = arena.allocate(16, 1);
        CHECK(resource.owns(next, 16, 1));
        CHECK(resource.allocate_calls == 8);
    }
    check_released(resource, 7);
}

TEST_CASE("ArenaAllocator grows for padding and leaves the unused tail of older slabs alone",
          "[arena_allocator]")
{
    TrackingResource resource;
    {
        ArenaAllocator arena(16, resource);
        auto* first = static_cast<std::byte*>(arena.allocate(13, 16));
        REQUIRE(resource.owns(first, 16, 16));
        first[12] = std::byte{42};

        // 旧 Slab 剩 3 字节，2 字节请求能放下，但加上 3 字节 Padding 就放不下。
        auto* second = static_cast<std::byte*>(arena.allocate(2, 8));
        REQUIRE(resource.owns(second, 32, 8));
        REQUIRE(arena.allocate(30, 1) == second + 2);

        // 旧 Slab 的尾部能容纳请求，当前 Slab 耗尽后仍应申请第三个 Slab。
        auto* third = arena.allocate(2, 1);
        CHECK(resource.owns(third, 64, 1));
        CHECK(first[12] == std::byte{42});
        CHECK(resource.allocate_calls == 3);
    }
    check_released(resource, 3);
}

TEST_CASE("ArenaAllocator can retry failed upstream growth while expanding slab metadata",
          "[arena_allocator][exception]")
{
    constexpr std::array<std::size_t, 4> sizes{4, 8, 16, 32};
    TrackingResource resource;
    {
        ArenaAllocator arena(sizes.front(), resource);
        std::array<std::byte*, sizes.size()> bases{};
        for (std::size_t i = 0; i < sizes.size(); ++i)
        {
            auto* storage = static_cast<std::byte*>(arena.allocate(sizes[i] - 2, 1));
            REQUIRE(resource.owns(storage, sizes[i], 1));
            storage[0] = static_cast<std::byte>(i + 1);
            bases[i] = storage;
        }

        resource.fail_next_allocation();
        CHECK_THROWS_AS(arena.allocate(3, 32), std::bad_alloc);
        CHECK(resource.allocate_calls == 5);
        CHECK(resource.outstanding_allocations == 4);
        CHECK(resource.deallocate_calls == 0);

        CHECK(arena.allocate(2, 1) == bases.back() + sizes.back() - 2);
        auto* fifth = arena.allocate(1, 32);
        CHECK(resource.owns(fifth, 64, 32));
        CHECK(resource.allocate_calls == 6);

        for (std::size_t i = 0; i < bases.size(); ++i)
        {
            REQUIRE(resource.owns(bases[i], sizes[i], 1));
            CHECK(bases[i][0] == static_cast<std::byte>(i + 1));
        }
    }
    check_released(resource, 5);
}

TEST_CASE("ArenaAllocator enforces the slab limit on both allocation paths",
          "[arena_allocator][exception]")
{
    RejectingResource resource;
    if constexpr (slabSizeLimit < std::numeric_limits<std::size_t>::max())
    {
        ArenaAllocator arena(8, resource);
        CHECK_THROWS_AS(arena.allocate(slabSizeLimit + 1, 64), std::bad_alloc);
        CHECK(resource.allocate_calls == 0);
    }

    SECTION("the largest representable large request reaches upstream unchanged")
    {
        ArenaAllocator arena(8, resource);
        CHECK_THROWS_AS(arena.allocate(slabSizeLimit, 64), std::bad_alloc);
    }
    SECTION("an ordinary request can be routed to a slab at the saturation limit")
    {
        ArenaAllocator arena(slabSizeLimit, resource);
        CHECK_THROWS_AS(arena.allocate(1, 64), std::bad_alloc);
    }

    CHECK(resource.allocate_calls == 1);
    CHECK(resource.requested_bytes == slabSizeLimit);
    CHECK(resource.requested_alignment == 64);
    CHECK(resource.deallocate_calls == 0);
}

TEST_CASE("ArenaAllocator stays lazy when resetting or releasing an empty arena",
          "[arena_allocator]")
{
    TrackingResource resource;
    {
        ArenaAllocator arena(8, resource);
        arena.reset();
        arena.release();
        arena.reset();
        arena.release();
        CHECK(resource.allocate_calls == 0);
    }
    check_released(resource, 0);
}

TEST_CASE("ArenaAllocator reset returns large-only storage and restores the initial threshold",
          "[arena_allocator]")
{
    TrackingResource resource;
    {
        ArenaAllocator arena(8, resource);
        CHECK(resource.owns(arena.allocate(9, 128), 9, 128));
        CHECK(resource.owns(arena.allocate(17, 64), 17, 64));

        arena.reset();
        check_released(resource, 2);
        CHECK(resource.allocate_calls == 2);

        CHECK(resource.owns(arena.allocate(9, 128), 9, 128));
        CHECK(resource.owns(arena.allocate(8, 8), 8, 8));
        CHECK(resource.allocate_calls == 4);
    }
    check_released(resource, 4);
}

TEST_CASE("ArenaAllocator repeated reset rewinds a single ordinary slab",
          "[arena_allocator]")
{
    TrackingResource resource;
    {
        ArenaAllocator arena(15, resource);
        auto* first = arena.allocate(13, 128);
        REQUIRE(resource.owns(first, 15, 128));
        const auto firstAddress = reinterpret_cast<std::uintptr_t>(first);

        arena.reset();
        arena.reset();
        CHECK(resource.outstanding_allocations == 1);
        CHECK(resource.deallocate_calls == 0);
        CHECK(resource.allocate_calls == 1);

        // 只检查新分配的地址，不访问 reset 前发出的存储。
        auto* reused = arena.allocate(15, 128);
        CHECK(resource.owns(reused, 15, 128));
        CHECK(reinterpret_cast<std::uintptr_t>(reused) == firstAddress);
        CHECK(resource.allocate_calls == 1);
    }
    check_released(resource, 1);
}

TEST_CASE("ArenaAllocator reset retains the first ordinary slab after metadata growth",
          "[arena_allocator]")
{
    constexpr std::array<std::size_t, 5> sizes{8, 16, 32, 64, 128};
    TrackingResource resource;
    std::size_t expected = sizes.size();
    {
        ArenaAllocator arena(sizes.front(), resource);
        auto* first = arena.allocate(sizes.front(), 128);
        REQUIRE(resource.owns(first, sizes.front(), 128));
        const auto firstAddress = reinterpret_cast<std::uintptr_t>(first);
        for (std::size_t i = 1; i < sizes.size(); ++i)
        {
            REQUIRE(resource.owns(arena.allocate(sizes[i], 64), sizes[i], 64));
        }

        SECTION("only ordinary slab descriptors have grown beyond inline capacity")
        {
            CHECK(resource.outstanding_allocations == sizes.size());
        }
        SECTION("both slab descriptor containers have grown beyond inline capacity")
        {
            for (std::size_t i = 0; i < 5; ++i)
            {
                REQUIRE(resource.owns(arena.allocate(257, 128), 257, 128));
            }
            expected += 5;
        }

        arena.reset();
        CHECK(resource.allocate_calls == expected);
        CHECK(resource.deallocate_calls == expected - 1);
        REQUIRE(resource.outstanding_allocations == 1);
        CHECK(resource.outstanding_bytes == sizes.front());
        CHECK_FALSE(resource.invalid_deallocation);

        auto* reused = arena.allocate(sizes.front(), 128);
        REQUIRE(resource.owns(reused, sizes.front(), 128));
        CHECK(reinterpret_cast<std::uintptr_t>(reused) == firstAddress);
        CHECK(resource.allocate_calls == expected);

        // reset 后的阈值为 16，17 字节走独立分配，9 字节补充 16 字节普通 Slab。
        CHECK(resource.owns(arena.allocate(17, 128), 17, 128));
        auto* second = static_cast<std::byte*>(arena.allocate(9, 8));
        REQUIRE(resource.owns(second, 16, 8));
        CHECK(arena.allocate(7, 1) == second + 9);
        expected += 2;
        CHECK(resource.allocate_calls == expected);

        arena.release();
        arena.reset();
        check_released(resource, expected);
    }
    check_released(resource, expected);
}

TEST_CASE("ArenaAllocator release returns all slabs and restarts the lazy growth policy",
          "[arena_allocator]")
{
    TrackingResource resource;
    std::size_t expected = 0;
    {
        ArenaAllocator arena(8, resource);
        SECTION("ordinary slabs only")
        {
            CHECK(resource.owns(arena.allocate(8, 64), 8, 64));
            CHECK(resource.owns(arena.allocate(16, 128), 16, 128));
            expected = 2;
        }
        SECTION("large slabs only")
        {
            CHECK(resource.owns(arena.allocate(9, 128), 9, 128));
            expected = 1;
        }
        SECTION("both ordinary and large slabs")
        {
            CHECK(resource.owns(arena.allocate(8, 64), 8, 64));
            CHECK(resource.owns(arena.allocate(16, 128), 16, 128));
            CHECK(resource.owns(arena.allocate(33, 128), 33, 128));
            expected = 3;
        }

        arena.release();
        check_released(resource, expected);
        arena.release();
        check_released(resource, expected);
        CHECK(resource.allocate_calls == expected);

        CHECK(resource.owns(arena.allocate(9, 128), 9, 128));
        CHECK(resource.owns(arena.allocate(8, 8), 8, 8));
        CHECK(resource.owns(arena.allocate(9, 8), 16, 8));
        expected += 3;
        CHECK(resource.allocate_calls == expected);

        arena.release();
        check_released(resource, expected);
    }
    check_released(resource, expected);
}
