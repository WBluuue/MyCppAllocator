#include "tracking_resource.hpp"

#include <mycppallocator/fixed_block_pool.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <random>
#include <stdexcept>
#include <vector>

namespace
{

using mycppallocator::CapacityPolicy;
using mycppallocator::FixedBlockPool;
using test_support::check_released;
using test_support::TrackingResource;

constexpr CapacityPolicy policies[] = {CapacityPolicy::Fixed, CapacityPolicy::Growable};

static_assert(requires(FixedBlockPool& pool, const FixedBlockPool& constPool)
{
    { constPool.capacity_blocks() } noexcept -> std::same_as<std::size_t>;
    { constPool.chunk_count() } noexcept -> std::same_as<std::size_t>;
    { pool.release() } noexcept -> std::same_as<void>;
});

void check_capacity(const FixedBlockPool& pool, const TrackingResource& resource,
                    std::size_t chunks)
{
    CHECK(pool.chunk_count() == chunks);
    CHECK(pool.capacity_blocks() == chunks * pool.blocks_per_chunk());
    CHECK(resource.outstanding_allocations == chunks);
    CHECK(resource.outstanding_bytes == chunks * pool.chunk_bytes());
    CHECK_FALSE(resource.invalid_deallocation);
}

void check_chunk_start(const FixedBlockPool& pool, const TrackingResource& resource, void* block)
{
    REQUIRE(resource.owns(block, pool.chunk_bytes(), pool.alignment()));
    CHECK(reinterpret_cast<std::uintptr_t>(block) % pool.alignment() == 0);
}

}

TEST_CASE("FixedBlockPool rejects an unnamed capacity policy before upstream allocation",
          "[fixed_block_pool][capacity]")
{
    TrackingResource resource;
    REQUIRE_THROWS_AS(FixedBlockPool(24, 16, 2, resource, static_cast<CapacityPolicy>(99)),
                      std::invalid_argument);
    CHECK(resource.allocate_calls == 0);
    check_released(resource, 0);
}

TEST_CASE("FixedBlockPool defaults to lazy fixed capacity and permits explicit growth",
          "[fixed_block_pool][capacity]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(24, 16, 2, resource);
        pool.reserve_blocks(0);
        check_capacity(pool, resource, 0);
        CHECK(resource.allocate_calls == 0);

        auto* first = pool.allocate();
        check_chunk_start(pool, resource, first);
        REQUIRE(pool.allocate() != nullptr);
        REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);
        CHECK(resource.allocate_calls == 1);

        pool.reserve_blocks(3);
        check_capacity(pool, resource, 2);
        pool.reserve_blocks(4);
        pool.reserve_blocks(1);
        pool.reserve_blocks(0);
        CHECK(resource.allocate_calls == 2);
        check_chunk_start(pool, resource, pool.allocate());
        REQUIRE(pool.allocate() != nullptr);
        REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);
        CHECK(resource.allocate_calls == 2);
        CHECK(resource.deallocate_calls == 0);
    }
    check_released(resource, 2);
}

TEST_CASE("FixedBlockPool automatic growth preserves user objects across nine chunks",
          "[fixed_block_pool][capacity]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(24, 16, 2, resource, CapacityPolicy::Growable);
        check_capacity(pool, resource, 0);
        CHECK(resource.allocate_calls == 0);
        std::array<int*, 18> objects{};
        void* nextInChunk = nullptr;
        for (std::size_t i = 0; i < objects.size(); ++i)
        {
            CAPTURE(i);
            void* block = pool.allocate();
            if (i % 2 == 0)
            {
                check_chunk_start(pool, resource, block);
                nextInChunk = static_cast<std::byte*>(block) + pool.stride();
            }
            else
            {
                REQUIRE(block == nextInChunk);
            }
            for (std::size_t j = 0; j < i; ++j)
            {
                REQUIRE(block != objects[j]);
                CHECK(*objects[j] == static_cast<int>(j));
            }
            objects[i] = std::construct_at(static_cast<int*>(block), static_cast<int>(i));
            const auto expectedChunks = i / 2 + 1;
            check_capacity(pool, resource, expectedChunks);
            CHECK(resource.allocate_calls == expectedChunks);
            CHECK(resource.deallocate_calls == 0);
        }
        for (auto* object : objects)
        {
            std::destroy_at(object);
        }
    }
    check_released(resource, 9);
}

TEST_CASE("FixedBlockPool uses all reserved chunks before applying its growth policy",
          "[fixed_block_pool][capacity]")
{
    for (auto policy : policies)
    {
        CAPTURE(static_cast<int>(policy));
        TrackingResource resource;
        const std::size_t expectedChunks = policy == CapacityPolicy::Fixed ? 3 : 4;
        {
            FixedBlockPool pool(25, 32, 2, resource, policy);
            pool.reserve_blocks(2);
            check_capacity(pool, resource, 1);
            pool.reserve_blocks(5);
            check_capacity(pool, resource, 3);

            for (int chunk = 0; chunk < 3; ++chunk)
            {
                auto* first = static_cast<std::byte*>(pool.allocate());
                check_chunk_start(pool, resource, first);
                REQUIRE(pool.allocate() == first + pool.stride());
                CHECK(resource.allocate_calls == 3);
            }

            if (policy == CapacityPolicy::Fixed)
            {
                REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);
            }
            else
            {
                check_chunk_start(pool, resource, pool.allocate());
            }
            check_capacity(pool, resource, expectedChunks);
            CHECK(resource.allocate_calls == expectedChunks);
        }
        check_released(resource, expectedChunks);
    }
}

TEST_CASE("FixedBlockPool reserve preserves the active cursor and cross-chunk free nodes",
          "[fixed_block_pool][capacity]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(24, 16, 3, resource);
        pool.reserve_blocks(6);
        auto* first = pool.allocate();
        auto* live = std::construct_at(static_cast<int*>(pool.allocate()), 73);
        REQUIRE(pool.allocate() != nullptr);
        auto* current = static_cast<std::byte*>(pool.allocate());
        check_chunk_start(pool, resource, current);
        void* nextInChunk = current + pool.stride();
        void* lastInChunk = current + 2 * pool.stride();
        pool.deallocate(first);
        pool.deallocate(current);

        // 两次跨越描述对象的容量边界时，旧 Chunk 上仍有游标、链表和用户对象。
        pool.reserve_blocks(13);
        check_capacity(pool, resource, 5);
        pool.reserve_blocks(25);
        check_capacity(pool, resource, 9);
        REQUIRE(resource.deallocate_calls == 0);
        CHECK(resource.allocate_calls == 9);
        REQUIRE(pool.allocate() == current);
        REQUIRE(pool.allocate() == first);
        REQUIRE(pool.allocate() == nextInChunk);
        CHECK(pool.allocate() == lastInChunk);
        CHECK(*live == 73);
        std::destroy_at(live);
    }
    check_released(resource, 9);
}

TEST_CASE("FixedBlockPool recycles across chunks before activating reserved capacity",
          "[fixed_block_pool][capacity]")
{
    for (auto policy : policies)
    {
        CAPTURE(static_cast<int>(policy));
        TrackingResource resource;
        {
            FixedBlockPool pool(24, 16, 2, resource, policy);
            pool.reserve_blocks(8);
            std::array<void*, 6> blocks{};
            for (std::size_t i = 0; i < blocks.size(); ++i)
            {
                blocks[i] = pool.allocate();
                REQUIRE(blocks[i] != nullptr);
                REQUIRE(std::find(blocks.begin(), blocks.begin() + i, blocks[i]) == blocks.begin() + i);
            }
            std::array<std::size_t, 4> order{0, 2, 4, 5};
            std::mt19937 engine(0xACED);
            std::shuffle(order.begin(), order.end(), engine);
            for (auto index : order)
            {
                pool.deallocate(blocks[index]);
            }
            for (auto it = order.rbegin(); it != order.rend(); ++it)
            {
                REQUIRE(pool.allocate() == blocks[*it]);
            }
            auto* next = pool.allocate();
            check_chunk_start(pool, resource, next);
            CHECK(std::find(blocks.begin(), blocks.end(), next) == blocks.end());
            CHECK(resource.allocate_calls == 4);
            CHECK(resource.deallocate_calls == 0);
        }
        check_released(resource, 4);
    }
}

TEST_CASE("FixedBlockPool can retry automatic growth after an upstream failure",
          "[fixed_block_pool][capacity]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(24, 16, 2, resource, CapacityPolicy::Growable);
        pool.reserve_blocks(8);
        auto* live = std::construct_at(static_cast<int*>(pool.allocate()), 37);
        auto* recycled = pool.allocate();
        REQUIRE(recycled != live);
        for (int i = 0; i < 6; ++i)
        {
            REQUIRE(pool.allocate() != nullptr);
        }
        pool.deallocate(recycled);
        resource.fail_next_allocation();
        REQUIRE(pool.allocate() == recycled);
        CHECK(resource.allocate_calls == 4);

        REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);
        CHECK(resource.allocate_calls == 5);
        CHECK(resource.deallocate_calls == 0);
        check_capacity(pool, resource, 4);
        CHECK(*live == 37);

        auto* first = static_cast<std::byte*>(pool.allocate());
        check_chunk_start(pool, resource, first);
        CHECK(pool.allocate() == first + pool.stride());
        CHECK(*live == 37);
        std::destroy_at(live);
        CHECK(resource.allocate_calls == 6);
        check_capacity(pool, resource, 5);
    }
    check_released(resource, 5);
}

TEST_CASE("FixedBlockPool rolls back reserve on an initially empty pool",
          "[fixed_block_pool][capacity]")
{
    constexpr std::size_t callsBeforeFailure[] = {0, 2};
    for (auto calls : callsBeforeFailure)
    {
        CAPTURE(calls);
        TrackingResource resource;
        {
            FixedBlockPool pool(24, 16, 2, resource);
            resource.fail_allocation_after(calls);
            REQUIRE_THROWS_AS(pool.reserve_blocks(13), std::bad_alloc);
            check_capacity(pool, resource, 0);
            check_released(resource, calls);
            CHECK(resource.allocate_calls == calls + 1);

            pool.reserve_blocks(5);
            check_capacity(pool, resource, 3);
            check_chunk_start(pool, resource, pool.allocate());
            CHECK(resource.allocate_calls == calls + 4);
        }
        check_released(resource, calls + 3);
    }
}

TEST_CASE("FixedBlockPool reserve rollback retains issued recycled and inactive blocks",
          "[fixed_block_pool][capacity]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(24, 16, 2, resource);
        pool.reserve_blocks(6);
        auto* recycled = pool.allocate();
        auto* held = std::construct_at(static_cast<int*>(pool.allocate()), 101);
        auto* active = static_cast<std::byte*>(pool.allocate());
        check_chunk_start(pool, resource, active);
        void* nextInChunk = active + pool.stride();
        pool.deallocate(recycled);

        // 描述对象从内联搬到堆上，随后两个新 Chunk 成功，第三个失败。
        resource.fail_allocation_after(2);
        REQUIRE_THROWS_AS(pool.reserve_blocks(13), std::bad_alloc);
        check_capacity(pool, resource, 3);
        CHECK(resource.allocate_calls == 6);
        CHECK(resource.successful_allocations == 5);
        CHECK(resource.deallocate_calls == 2);
        CHECK(*held == 101);

        REQUIRE(pool.allocate() == recycled);
        REQUIRE(pool.allocate() == nextInChunk);
        check_chunk_start(pool, resource, pool.allocate());
        REQUIRE(pool.allocate() != nullptr);
        REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);
        CHECK(resource.allocate_calls == 6);

        pool.reserve_blocks(9);
        check_capacity(pool, resource, 5);
        check_chunk_start(pool, resource, pool.allocate());
        CHECK(*held == 101);
        std::destroy_at(held);
        CHECK(resource.allocate_calls == 8);
    }
    check_released(resource, 7);
}

TEST_CASE("FixedBlockPool rejects block and metadata capacity overflow before allocation",
          "[fixed_block_pool][capacity]")
{
    constexpr auto limit = std::numeric_limits<std::size_t>::max();
    TrackingResource resource;
    {
        FixedBlockPool small(24, 16, 1, resource);
        const auto perChunk = std::bit_floor(limit / small.stride());
        REQUIRE(perChunk > 1);
        FixedBlockPool big(24, 16, perChunk, resource);

        // 最大请求需要向上再补一个 Chunk，其总 Block 数超出 size_t。
        REQUIRE_THROWS_AS(big.reserve_blocks(limit), std::length_error);
        check_capacity(big, resource, 0);
        CHECK(resource.allocate_calls == 0);

        auto* first = small.allocate();
        // 每 Chunk 一个 Block，Block 数能表示，但描述对象数量超过 allocator 上限。
        REQUIRE_THROWS_AS(small.reserve_blocks(limit), std::length_error);
        check_capacity(small, resource, 1);
        CHECK(resource.allocate_calls == 1);
        small.deallocate(first);
        REQUIRE(small.allocate() == first);
    }
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool release discards all chunk state and preserves its policy",
          "[fixed_block_pool][capacity]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(24, 16, 2, resource, CapacityPolicy::Growable);
        pool.release();
        check_capacity(pool, resource, 0);
        check_released(resource, 0);

        pool.reserve_blocks(13);
        check_capacity(pool, resource, 7);
        auto* first = pool.allocate();
        check_chunk_start(pool, resource, first);
        auto* second = pool.allocate();
        REQUIRE(second != nullptr);
        REQUIRE(second != first);
        check_chunk_start(pool, resource, pool.allocate());
        pool.deallocate(second);

        // 有已发放的原始存储、链表及未激活的 Chunk，且描述对象已在堆上。
        pool.release();
        check_capacity(pool, resource, 0);
        check_released(resource, 7);
        pool.release();
        check_released(resource, 7);
        CHECK(pool.block_size() == 24);
        CHECK(pool.alignment() >= 16);
        CHECK(pool.blocks_per_chunk() == 2);

        check_chunk_start(pool, resource, pool.allocate());
        REQUIRE(pool.allocate() != nullptr);
        check_chunk_start(pool, resource, pool.allocate());
        check_capacity(pool, resource, 2);
        pool.release();
        check_released(resource, 9);

        pool.reserve_blocks(5);
        check_capacity(pool, resource, 3);
        check_chunk_start(pool, resource, pool.allocate());
        CHECK(resource.allocate_calls == 12);
    }
    check_released(resource, 12);
}

TEST_CASE("FixedBlockPool matches seeded capacity and recycling models for both policies",
          "[fixed_block_pool][capacity]")
{
    constexpr std::size_t perChunk = 3;
    constexpr std::size_t maxBlocks = 30;
    struct Active
    {
        std::size_t index;
        int* object;
        int value;
    };

    for (auto policy : policies)
    {
        CAPTURE(static_cast<int>(policy));
        TrackingResource resource;
        std::size_t capacity = 0;
        {
            FixedBlockPool pool(24, 16, perChunk, resource, policy);
            std::array<void*, maxBlocks> addresses{};
            std::vector<Active> live;
            std::vector<std::size_t> returned;
            std::size_t nextUnused = 0;
            std::mt19937 engine(0xC4A5);
            for (int step = 0; step < 1200; ++step)
            {
                CAPTURE(step, capacity, nextUnused);
                const auto operation = engine() % 5;
                if ((operation == 0 && !live.empty()) || live.size() == maxBlocks)
                {
                    const auto slot = engine() % live.size();
                    const auto entry = live[slot];
                    CHECK(*entry.object == entry.value);
                    std::destroy_at(entry.object);
                    pool.deallocate(addresses[entry.index]);
                    returned.push_back(entry.index);
                    live[slot] = live.back();
                    live.pop_back();
                }
                else if (operation == 1)
                {
                    const auto requested = engine() % (maxBlocks + 1);
                    const auto rounded = (requested + perChunk - 1) / perChunk * perChunk;
                    pool.reserve_blocks(requested);
                    capacity = std::max(capacity, rounded);
                }
                else if (returned.empty() && nextUnused == capacity
                         && capacity != 0 && policy == CapacityPolicy::Fixed)
                {
                    REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);
                }
                else
                {
                    void* block = pool.allocate();
                    std::size_t index;
                    if (!returned.empty())
                    {
                        index = returned.back();
                        returned.pop_back();
                    }
                    else
                    {
                        if (nextUnused == capacity)
                        {
                            capacity += perChunk;
                        }
                        index = nextUnused++;
                        if (index % perChunk == 0)
                        {
                            check_chunk_start(pool, resource, block);
                            auto* base = static_cast<std::byte*>(block);
                            for (std::size_t i = 0; i < perChunk; ++i)
                            {
                                addresses[index + i] = base + i * pool.stride();
                            }
                        }
                    }

                    REQUIRE(block == addresses[index]);
                    REQUIRE(std::none_of(live.begin(), live.end(),
                                         [block](const Active& entry) { return entry.object == block; }));
                    live.push_back({index, std::construct_at(static_cast<int*>(block), step), step});
                }

                CHECK(live.size() + returned.size() == nextUnused);
                check_capacity(pool, resource, capacity / perChunk);
                CHECK(resource.allocate_calls == capacity / perChunk);
                REQUIRE(resource.deallocate_calls == 0);
                for (const auto& entry : live)
                {
                    CHECK(*entry.object == entry.value);
                }
            }
            for (const auto& entry : live)
            {
                std::destroy_at(entry.object);
                pool.deallocate(addresses[entry.index]);
            }
        }
        check_released(resource, capacity / perChunk);
    }
}
