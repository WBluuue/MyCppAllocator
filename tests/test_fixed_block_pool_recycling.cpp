#include "tracking_resource.hpp"

#include <mycppallocator/fixed_block_pool.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <random>
#include <vector>

namespace
{

using mycppallocator::FixedBlockPool;
using test_support::check_released;
using test_support::TrackingResource;

static_assert(requires(FixedBlockPool& pool, void* p)
{
    { pool.deallocate(p) } noexcept -> std::same_as<void>;
});

template<std::size_t Count>
std::array<void*, Count> issue_first_blocks(FixedBlockPool& pool, const TrackingResource& resource)
{
    auto* base = static_cast<std::byte*>(pool.allocate());
    REQUIRE(resource.owns(base, pool.chunk_bytes(), pool.alignment()));
    std::array<void*, Count> blocks{};
    blocks[0] = base;
    for (std::size_t i = 1; i < Count; ++i)
    {
        blocks[i] = pool.allocate();
        REQUIRE(blocks[i] == base + i * pool.stride());
    }
    return blocks;
}

void check_one_live_chunk(const TrackingResource& resource)
{
    CHECK(resource.allocate_calls == 1);
    CHECK(resource.successful_allocations == 1);
    CHECK(resource.deallocate_calls == 0);
    CHECK(resource.outstanding_allocations == 1);
    CHECK_FALSE(resource.invalid_deallocation);
}

struct LifetimeCounts
{
    int constructed = 0;
    int destroyed = 0;
};

template<std::size_t Alignment>
struct alignas(Alignment) TrackedValue
{
    LifetimeCounts& counts;
    int value;

    TrackedValue(LifetimeCounts& counts, int value)
        : counts(counts), value(value)
    {
        ++counts.constructed;
    }

    ~TrackedValue() { ++counts.destroyed; }
};

}

TEST_CASE("FixedBlockPool repeatedly recycles a single block",
          "[fixed_block_pool][free_list]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(32, 16, 1, resource);
        const auto blocks = issue_first_blocks<1>(pool, resource);
        void* block = blocks[0];
        for (int cycle = 0; cycle < 64; ++cycle)
        {
            CAPTURE(cycle);
            pool.deallocate(block);
            block = pool.allocate();
            REQUIRE(block == blocks[0]);
        }
        pool.deallocate(block);
        check_one_live_chunk(resource);
    }
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool reuses blocks in reverse order of return",
          "[fixed_block_pool][free_list]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(32, 16, 4, resource);
        const auto blocks = issue_first_blocks<3>(pool, resource);
        pool.deallocate(blocks[1]);
        pool.deallocate(blocks[0]);
        pool.deallocate(blocks[2]);

        CHECK(pool.allocate() == blocks[2]);
        CHECK(pool.allocate() == blocks[0]);
        CHECK(pool.allocate() == blocks[1]);
        check_one_live_chunk(resource);
    }
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool recycles before issuing untouched bump blocks",
          "[fixed_block_pool][free_list]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(24, 16, 3, resource);
        const auto blocks = issue_first_blocks<2>(pool, resource);
        // 在回收前取得仍未使用的第三个块地址。
        const void* next = static_cast<std::byte*>(blocks[0]) + 2 * pool.stride();
        pool.deallocate(blocks[0]);

        REQUIRE(pool.allocate() == blocks[0]);
        CHECK(pool.allocate() == next);
        CHECK_THROWS_AS(pool.allocate(), std::bad_alloc);
        check_one_live_chunk(resource);
    }
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool recycles single blocks and batches after bump exhaustion",
          "[fixed_block_pool][free_list]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(32, 16, 4, resource);
        const auto blocks = issue_first_blocks<4>(pool, resource);
        REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);

        pool.deallocate(blocks[1]);
        REQUIRE(pool.allocate() == blocks[1]);
        REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);

        for (int cycle = 0; cycle < 16; ++cycle)
        {
            CAPTURE(cycle);
            for (auto* block : blocks)
            {
                pool.deallocate(block);
            }
            for (auto it = blocks.rbegin(); it != blocks.rend(); ++it)
            {
                REQUIRE(pool.allocate() == *it);
            }
            REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);
            check_one_live_chunk(resource);
        }
    }
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool partial recycling preserves live blocks and their contents",
          "[fixed_block_pool][free_list]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(32, 16, 4, resource);
        const auto blocks = issue_first_blocks<4>(pool, resource);
        auto* first = std::construct_at(static_cast<int*>(blocks[0]), 23);
        auto* third = std::construct_at(static_cast<int*>(blocks[2]), 47);

        pool.deallocate(blocks[1]);
        pool.deallocate(blocks[3]);
        REQUIRE(pool.allocate() == blocks[3]);
        REQUIRE(pool.allocate() == blocks[1]);
        CHECK_THROWS_AS(pool.allocate(), std::bad_alloc);
        CHECK(*first == 23);
        CHECK(*third == 47);
        std::destroy_at(first);
        std::destroy_at(third);
        check_one_live_chunk(resource);
    }
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool recycles small and padded blocks at their effective alignment",
          "[fixed_block_pool][free_list]")
{
    constexpr std::size_t alignments[] = {1, 16, 32, 64, 128};
    for (auto alignment : alignments)
    {
        CAPTURE(alignment);
        TrackingResource resource;
        {
            const std::size_t size = alignment == 1 ? 1 : 25;
            FixedBlockPool pool(size, alignment, 2, resource);
            CHECK(pool.alignment() >= std::max(alignment, alignof(void*)));
            CHECK(pool.stride() >= sizeof(void*));
            CHECK(pool.stride() > size);
            const auto blocks = issue_first_blocks<2>(pool, resource);
            for (int cycle = 0; cycle < 3; ++cycle)
            {
                for (auto* block : blocks)
                {
                    pool.deallocate(block);
                }
                for (auto it = blocks.rbegin(); it != blocks.rend(); ++it)
                {
                    auto* reused = pool.allocate();
                    REQUIRE(reused == *it);
                    CHECK(reinterpret_cast<std::uintptr_t>(reused) % pool.alignment() == 0);
                }
            }
            check_one_live_chunk(resource);
        }
        check_released(resource, 1);
    }
}

TEST_CASE("FixedBlockPool storage can host different nontrivial objects across recycling",
          "[fixed_block_pool][free_list]")
{
    using First = TrackedValue<alignof(LifetimeCounts*)>;
    using Second = TrackedValue<32>;
    LifetimeCounts firstCounts;
    LifetimeCounts secondCounts;
    TrackingResource resource;
    {
        FixedBlockPool pool(std::max(sizeof(First), sizeof(Second)),
                            std::max(alignof(First), alignof(Second)), 1, resource);
        void* storage = issue_first_blocks<1>(pool, resource)[0];
        auto* first = std::construct_at(static_cast<First*>(storage), firstCounts, 17);
        CHECK(first->value == 17);
        CHECK(firstCounts.constructed == 1);
        CHECK(firstCounts.destroyed == 0);
        std::destroy_at(first);
        pool.deallocate(storage);
        CHECK(firstCounts.destroyed == 1);

        // 只保留存储地址，第二个对象通过 construct_at 返回的新指针访问。
        void* reused = pool.allocate();
        REQUIRE(reused == storage);
        auto* second = std::construct_at(static_cast<Second*>(reused), secondCounts, 59);
        CHECK(second->value == 59);
        CHECK(secondCounts.constructed == 1);
        CHECK(secondCounts.destroyed == 0);
        std::destroy_at(second);
        pool.deallocate(reused);
        check_one_live_chunk(resource);
    }
    CHECK(firstCounts.constructed == 1);
    CHECK(firstCounts.destroyed == 1);
    CHECK(secondCounts.constructed == 1);
    CHECK(secondCounts.destroyed == 1);
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool matches a seeded recycling model",
          "[fixed_block_pool][free_list]")
{
    constexpr std::size_t capacity = 16;
    TrackingResource resource;
    {
        FixedBlockPool pool(24, 16, capacity, resource);
        auto* base = static_cast<std::byte*>(issue_first_blocks<1>(pool, resource)[0]);
        // 在任何块被回收前，用 Chunk 起点与公开布局枚举可用地址。
        std::array<void*, capacity> addresses{};
        for (std::size_t i = 0; i < capacity; ++i)
        {
            addresses[i] = base + i * pool.stride();
        }

        std::vector<std::size_t> issued{0};
        std::vector<std::size_t> returned;
        std::size_t nextUnused = 1;
        std::size_t reuseCount = 0;
        std::size_t exhaustionCount = 0;
        std::mt19937 generator(0xF17E);
        for (int step = 0; step < 2000; ++step)
        {
            CAPTURE(step, nextUnused, reuseCount, exhaustionCount);
            if (!issued.empty() && generator() % 3 == 0)
            {
                const auto slot = generator() % issued.size();
                const auto index = issued[slot];
                pool.deallocate(addresses[index]);
                issued[slot] = issued.back();
                issued.pop_back();
                returned.push_back(index);
            }
            else if (returned.empty() && nextUnused == capacity)
            {
                REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);
                ++exhaustionCount;
            }
            else
            {
                std::size_t expected;
                if (returned.empty())
                {
                    expected = nextUnused++;
                }
                else
                {
                    expected = returned.back();
                    returned.pop_back();
                    ++reuseCount;
                }

                REQUIRE(std::find(issued.begin(), issued.end(), expected) == issued.end());
                REQUIRE(pool.allocate() == addresses[expected]);
                issued.push_back(expected);
            }
            CHECK(issued.size() + returned.size() == nextUnused);
            CHECK(nextUnused <= capacity);
            CHECK(resource.allocate_calls == 1);
        }
        CHECK(reuseCount > 0);
        CHECK(exhaustionCount > 0);
        for (auto index : issued)
        {
            pool.deallocate(addresses[index]);
        }
        check_one_live_chunk(resource);
    }
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool accepts null without affecting either allocation path",
          "[fixed_block_pool][free_list]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(24, 16, 2, resource);
        pool.deallocate(nullptr);
        CHECK(resource.allocate_calls == 0);
        check_released(resource, 0);

        auto* first = static_cast<std::byte*>(issue_first_blocks<1>(pool, resource)[0]);
        const void* next = first + pool.stride();
        pool.deallocate(nullptr);
        pool.deallocate(first);
        pool.deallocate(nullptr);

        REQUIRE(pool.allocate() == first);
        CHECK(pool.allocate() == next);
        CHECK_THROWS_AS(pool.allocate(), std::bad_alloc);
        check_one_live_chunk(resource);
    }
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool returns its chunk with an empty partial or full free list",
          "[fixed_block_pool][free_list]")
{
    constexpr std::size_t returnedCounts[] = {0, 1, 3};
    for (auto returned : returnedCounts)
    {
        CAPTURE(returned);
        TrackingResource resource;
        {
            FixedBlockPool pool(32, 16, 3, resource);
            const auto blocks = issue_first_blocks<3>(pool, resource);
            for (std::size_t i = 0; i < returned; ++i)
            {
                pool.deallocate(blocks[i]);
            }
            check_one_live_chunk(resource);
        }
        check_released(resource, 1);
    }
}
