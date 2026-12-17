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
#include <new>
#include <stdexcept>
#include <type_traits>

namespace
{

using mycppallocator::FixedBlockPool;
using test_support::check_released;
using test_support::TrackingResource;

// 复现仅含自引用指针的节点布局，使测试适配当前平台的大小和对齐。
struct FreeNodeLayout
{
    FreeNodeLayout* next;
};

constexpr auto sizeLimit = std::numeric_limits<std::size_t>::max();

static_assert(!std::is_copy_constructible_v<FixedBlockPool>);
static_assert(!std::is_copy_assignable_v<FixedBlockPool>);
static_assert(!std::is_move_constructible_v<FixedBlockPool>);
static_assert(!std::is_move_assignable_v<FixedBlockPool>);

static_assert(requires(const FixedBlockPool& pool)
{
    { pool.block_size() } noexcept -> std::same_as<std::size_t>;
    { pool.alignment() } noexcept -> std::same_as<std::size_t>;
    { pool.stride() } noexcept -> std::same_as<std::size_t>;
    { pool.blocks_per_chunk() } noexcept -> std::same_as<std::size_t>;
    { pool.chunk_bytes() } noexcept -> std::same_as<std::size_t>;
});

static_assert(requires(FixedBlockPool& pool)
{
    { pool.allocate() } -> std::same_as<void*>;
    requires (!noexcept(pool.allocate()));
});

}

TEST_CASE("FixedBlockPool preserves aligned block sizes and rounds up others", "[fixed_block_pool]")
{
    const std::size_t alignment = std::max(std::size_t{16}, alignof(FreeNodeLayout));
    const std::size_t alignedSize = alignment * (sizeof(FreeNodeLayout) / alignment + 2);
    const FixedBlockPool aligned(alignedSize, alignment, 3);
    CHECK(aligned.block_size() == alignedSize);
    CHECK(aligned.alignment() == alignment);
    CHECK(aligned.stride() == alignedSize);
    CHECK(aligned.blocks_per_chunk() == 3);
    CHECK(aligned.chunk_bytes() == alignedSize * 3);

    if constexpr (sizeof(FreeNodeLayout) <= 24 && alignof(FreeNodeLayout) <= 16)
    {
        const FixedBlockPool padded(24, 16, 5);
        CHECK(padded.block_size() == 24);
        CHECK(padded.stride() == 32);
        CHECK(padded.chunk_bytes() == 160);
    }
}

TEST_CASE("FixedBlockPool small blocks fit a free node", "[fixed_block_pool]")
{
    constexpr std::size_t sizes[] = {1, 2, 4};
    for (auto size : sizes)
    {
        CAPTURE(size);
        const FixedBlockPool pool(size, 1, 2);
        CHECK(pool.block_size() == size);
        CHECK(pool.alignment() == alignof(FreeNodeLayout));
        CHECK(pool.stride() == std::max(size, sizeof(FreeNodeLayout)));
    }
}

TEST_CASE("FixedBlockPool computes layouts for larger alignments", "[fixed_block_pool]")
{
    constexpr std::size_t alignments[] = {16, 32, 64, 128};
    for (auto requestedAlignment : alignments)
    {
        CAPTURE(requestedAlignment);
        const FixedBlockPool pool(1, requestedAlignment, 3);
        const auto alignment = std::max(requestedAlignment, alignof(FreeNodeLayout));
        CHECK(pool.alignment() == alignment);
        REQUIRE(pool.stride() >= sizeof(FreeNodeLayout));
        CHECK(pool.stride() % alignment == 0);
        CHECK(pool.stride() - sizeof(FreeNodeLayout) < alignment);
    }
}

TEST_CASE("FixedBlockPool rejects invalid layout inputs", "[fixed_block_pool]")
{
    CHECK_THROWS_AS(FixedBlockPool(0, 8, 1), std::invalid_argument);
    CHECK_THROWS_AS(FixedBlockPool(8, 0, 1), std::invalid_argument);
    CHECK_THROWS_AS(FixedBlockPool(8, 3, 1), std::invalid_argument);
    CHECK_THROWS_AS(FixedBlockPool(8, 24, 1), std::invalid_argument);
    CHECK_THROWS_AS(FixedBlockPool(8, 8, 0), std::invalid_argument);

    // 即使布局也会溢出，非法块数仍应在计算布局之前被拒绝。
    CHECK_THROWS_AS(FixedBlockPool(sizeLimit, 2, 0), std::invalid_argument);
}

TEST_CASE("FixedBlockPool rejects stride rounding overflow", "[fixed_block_pool]")
{
    CHECK_THROWS_AS(FixedBlockPool(sizeLimit, 2, 1), std::length_error);
}

TEST_CASE("FixedBlockPool rejects chunk multiplication overflow", "[fixed_block_pool]")
{
    constexpr auto stride = std::max(std::size_t{2}, sizeof(FreeNodeLayout));
    constexpr auto maxBlocks = sizeLimit / stride;
    CHECK_THROWS_AS(FixedBlockPool(stride, alignof(FreeNodeLayout), maxBlocks + 1),
                    std::length_error);
}

TEST_CASE("FixedBlockPool accepts layouts at the representable boundary", "[fixed_block_pool]")
{
    constexpr auto alignment = std::max(std::size_t{2}, alignof(FreeNodeLayout));
    constexpr auto largestAlignedSize = sizeLimit - sizeLimit % alignment;

    // 这组请求需要补一个字节，补齐后仍能用 size_t 表示。
    const FixedBlockPool rounded(largestAlignedSize - 1, alignment, 1);
    CHECK(rounded.stride() == largestAlignedSize);
    CHECK(rounded.chunk_bytes() == largestAlignedSize);

    constexpr auto chunkStride = std::max(std::size_t{2}, sizeof(FreeNodeLayout));
    const FixedBlockPool manyBlocks(chunkStride, alignof(FreeNodeLayout), sizeLimit / chunkStride);
    CHECK(manyBlocks.stride() == chunkStride);
    CHECK(manyBlocks.chunk_bytes() == sizeLimit - sizeLimit % chunkStride);

    // 最大的数值对齐只参与布局计算，不会传给平台分配函数。
    const auto largestAlignment = std::bit_floor(sizeLimit);
    const FixedBlockPool largeAlignment(1, largestAlignment, 1);
    CHECK(largeAlignment.alignment() == largestAlignment);
    CHECK(largeAlignment.stride() == largestAlignment);
}

TEST_CASE("FixedBlockPool layout satisfies its invariants", "[fixed_block_pool]")
{
    struct Request
    {
        std::size_t size;
        std::size_t alignment;
        std::size_t count;
    };

    constexpr Request requests[] = {{1, 1, 1}, {7, 8, 5}, {24, 16, 3}, {100, 64, 4}, {257, 128, 7}};
    for (const auto& [size, alignment, count] : requests)
    {
        CAPTURE(size, alignment, count);
        const FixedBlockPool pool(size, alignment, count);
        CHECK(pool.block_size() == size);
        CHECK(pool.blocks_per_chunk() == count);
        REQUIRE(pool.alignment() == std::max(alignment, alignof(FreeNodeLayout)));
        REQUIRE(pool.stride() >= size);
        REQUIRE(pool.stride() >= sizeof(FreeNodeLayout));
        CHECK(pool.stride() % pool.alignment() == 0);
        REQUIRE(pool.blocks_per_chunk() <= sizeLimit / pool.stride());
        CHECK(pool.chunk_bytes() == pool.stride() * pool.blocks_per_chunk());
    }
}

TEST_CASE("FixedBlockPool leaves an unused pool without an upstream allocation",
          "[fixed_block_pool][bump_pointer]")
{
    TrackingResource resource;
    {
        const FixedBlockPool pool(64, 16, 4, resource);
        CHECK(pool.block_size() == 64);
        CHECK(pool.blocks_per_chunk() == 4);
        CHECK(pool.alignment() == std::max(std::size_t{16}, alignof(FreeNodeLayout)));
        CHECK(pool.stride() >= pool.block_size());
        CHECK(pool.chunk_bytes() == pool.stride() * 4);
        CHECK(resource.allocate_calls == 0);
    }
    check_released(resource, 0);
}

TEST_CASE("FixedBlockPool first allocation acquires one chunk with the effective layout",
          "[fixed_block_pool][bump_pointer]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(1, 1, 4, resource);
        auto* block = pool.allocate();
        REQUIRE(block != nullptr);
        CHECK(pool.alignment() == alignof(FreeNodeLayout));
        CHECK(pool.stride() == sizeof(FreeNodeLayout));
        CHECK(reinterpret_cast<std::uintptr_t>(block) % pool.alignment() == 0);
        CHECK(resource.owns(block, pool.chunk_bytes(), pool.alignment()));
        CHECK(resource.allocate_calls == 1);
        CHECK(resource.successful_allocations == 1);
        CHECK(resource.outstanding_allocations == 1);
        CHECK(resource.outstanding_bytes == pool.chunk_bytes());
        CHECK(resource.deallocate_calls == 0);
    }
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool bumps within one chunk and preserves all blocks after exhaustion",
          "[fixed_block_pool][bump_pointer]")
{
    TrackingResource resource;
    {
        constexpr std::size_t blockCount = 5;
        FixedBlockPool pool(24, 16, blockCount, resource);
        auto* base = static_cast<std::byte*>(pool.allocate());
        REQUIRE(resource.owns(base, pool.chunk_bytes(), pool.alignment()));

        // 只在已确认的同一 Chunk 字节数组内计算期望地址，并写入已返回块的首尾字节。
        std::array<std::byte*, blockCount> blocks{};
        for (std::size_t i = 0; i < blocks.size(); ++i)
        {
            CAPTURE(i);
            blocks[i] = i == 0 ? base : static_cast<std::byte*>(pool.allocate());
            REQUIRE(blocks[i] == base + i * pool.stride());
            CHECK(reinterpret_cast<std::uintptr_t>(blocks[i]) % pool.alignment() == 0);
            blocks[i][0] = static_cast<std::byte>(i + 1);
            blocks[i][pool.block_size() - 1] = static_cast<std::byte>(i + 32);
        }

        CHECK(resource.allocate_calls == 1);
        CHECK_THROWS_AS(pool.allocate(), std::bad_alloc);
        CHECK_THROWS_AS(pool.allocate(), std::bad_alloc);
        CHECK(resource.allocate_calls == 1);
        REQUIRE(resource.deallocate_calls == 0);
        CHECK(resource.outstanding_allocations == 1);
        for (std::size_t i = 0; i < blocks.size(); ++i)
        {
            CAPTURE(i);
            CHECK(blocks[i][0] == static_cast<std::byte>(i + 1));
            CHECK(blocks[i][pool.block_size() - 1] == static_cast<std::byte>(i + 32));
        }
    }
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool keeps padded blocks aligned across successive allocations",
          "[fixed_block_pool][bump_pointer]")
{
    constexpr std::size_t alignments[] = {alignof(std::uint64_t), 16, 32, 64, 128};
    for (auto alignment : alignments)
    {
        CAPTURE(alignment);
        TrackingResource resource;
        {
            FixedBlockPool pool(25, alignment, 3, resource);
            const auto effectiveAlignment = std::max(alignment, alignof(FreeNodeLayout));
            REQUIRE(pool.alignment() == effectiveAlignment);
            CHECK(pool.stride() > pool.block_size());
            const auto* first = static_cast<std::byte*>(pool.allocate());
            REQUIRE(resource.owns(first, pool.chunk_bytes(), effectiveAlignment));
            for (std::size_t i = 0; i < pool.blocks_per_chunk(); ++i)
            {
                const auto* block = i == 0 ? first : static_cast<std::byte*>(pool.allocate());
                REQUIRE(block == first + i * pool.stride());
                CHECK(reinterpret_cast<std::uintptr_t>(block) % effectiveAlignment == 0);
            }
            CHECK(resource.allocate_calls == 1);
        }
        check_released(resource, 1);
    }
}

TEST_CASE("FixedBlockPool allocates one block with the default upstream and then exhausts",
          "[fixed_block_pool][bump_pointer]")
{
    FixedBlockPool pool(32, 16, 1);
    auto* block = pool.allocate();
    REQUIRE(block != nullptr);
    CHECK(reinterpret_cast<std::uintptr_t>(block) % pool.alignment() == 0);
    CHECK_THROWS_AS(pool.allocate(), std::bad_alloc);
}

TEST_CASE("FixedBlockPool retries the first chunk after an upstream failure",
          "[fixed_block_pool][bump_pointer]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(24, 16, 3, resource);
        const auto blockSize = pool.block_size();
        const auto alignment = pool.alignment();
        const auto stride = pool.stride();
        const auto count = pool.blocks_per_chunk();
        const auto bytes = pool.chunk_bytes();

        resource.fail_next_allocation();
        REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);
        CHECK(resource.allocate_calls == 1);
        check_released(resource, 0);
        CHECK(pool.block_size() == blockSize);
        CHECK(pool.alignment() == alignment);
        CHECK(pool.stride() == stride);
        CHECK(pool.blocks_per_chunk() == count);
        CHECK(pool.chunk_bytes() == bytes);

        const auto* first = static_cast<std::byte*>(pool.allocate());
        REQUIRE(resource.owns(first, bytes, alignment));
        for (std::size_t i = 1; i < count; ++i)
        {
            CHECK(pool.allocate() == first + i * stride);
        }
        CHECK_THROWS_AS(pool.allocate(), std::bad_alloc);
        CHECK(resource.allocate_calls == 2);
        CHECK(resource.outstanding_allocations == 1);
    }
    check_released(resource, 1);
}

TEST_CASE("FixedBlockPool destruction returns a partially used chunk exactly once",
          "[fixed_block_pool][bump_pointer]")
{
    constexpr std::size_t issuedCounts[] = {1, 2};
    for (auto issued : issuedCounts)
    {
        CAPTURE(issued);
        TrackingResource resource;
        {
            FixedBlockPool pool(24, 16, 4, resource);
            for (std::size_t i = 0; i < issued; ++i)
            {
                REQUIRE(pool.allocate() != nullptr);
            }
            CHECK(resource.allocate_calls == 1);
            CHECK(resource.deallocate_calls == 0);
        }
        check_released(resource, 1);
    }
}

TEST_CASE("FixedBlockPool destruction after a failed first allocation has nothing to return",
          "[fixed_block_pool][bump_pointer]")
{
    TrackingResource resource;
    {
        FixedBlockPool pool(24, 16, 4, resource);
        resource.fail_next_allocation();
        REQUIRE_THROWS_AS(pool.allocate(), std::bad_alloc);
        CHECK(resource.allocate_calls == 1);
    }
    check_released(resource, 0);
}
