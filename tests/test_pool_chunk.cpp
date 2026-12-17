#include "tracking_resource.hpp"

#include <mycppallocator/detail/pool_chunk.hpp>
#include <mycppallocator/small_vector.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace
{

using mycppallocator::detail::PoolChunk;
using mycppallocator::SmallVector;
using test_support::check_released;
using test_support::TrackingResource;

static_assert(!std::is_copy_constructible_v<PoolChunk>);
static_assert(!std::is_copy_assignable_v<PoolChunk>);
static_assert(std::is_move_constructible_v<PoolChunk>);
static_assert(std::is_move_assignable_v<PoolChunk>);
static_assert(std::is_nothrow_move_constructible_v<PoolChunk>);
static_assert(std::is_nothrow_move_assignable_v<PoolChunk>);
static_assert(std::is_nothrow_destructible_v<PoolChunk>);

static_assert(requires(PoolChunk& chunk, const PoolChunk& constChunk)
{
    { chunk.data() } noexcept -> std::same_as<std::byte*>;
    { constChunk.data() } noexcept -> std::same_as<const std::byte*>;
    { constChunk.bytes() } noexcept -> std::same_as<std::size_t>;
    { constChunk.alignment() } noexcept -> std::same_as<std::size_t>;
});

constexpr std::size_t chunkBytes = 37;
constexpr std::size_t chunkAlignment = 64;

void check_empty(const PoolChunk& chunk)
{
    CHECK(chunk.data() == nullptr);
    CHECK(chunk.bytes() == 0);
    CHECK(chunk.alignment() == 0);
}

const std::byte* mark_chunk(PoolChunk& chunk, std::size_t index)
{
    // PoolChunk 构造时已开始字节数组的生命周期，直接写入标记。
    REQUIRE(chunk.data() != nullptr);
    REQUIRE(chunk.bytes() == chunkBytes);
    auto* bytes = chunk.data();
    bytes[0] = static_cast<std::byte>(index + 1);
    bytes[chunkBytes - 1] = static_cast<std::byte>(index + 32);
    return bytes;
}

void check_chunk(const PoolChunk& chunk, const std::byte* address, std::size_t index)
{
    CAPTURE(index);
    REQUIRE(chunk.data() == address);
    REQUIRE(chunk.bytes() == chunkBytes);
    CHECK(chunk.alignment() == chunkAlignment);
    CHECK(address[0] == static_cast<std::byte>(index + 1));
    CHECK(address[chunkBytes - 1] == static_cast<std::byte>(index + 32));
}

void check_chunks(std::span<const PoolChunk> chunks, std::span<const std::byte* const> addresses)
{
    REQUIRE(chunks.size() == addresses.size());
    for (std::size_t i = 0; i < chunks.size(); ++i)
    {
        check_chunk(chunks[i], addresses[i], i);
    }
}

void check_small_vector_allocation_failure(std::size_t initialSize)
{
    TrackingResource resource;
    {
        SmallVector<PoolChunk, 4> chunks;
        std::array<const std::byte*, 9> addresses{};
        for (std::size_t i = 0; i < initialSize; ++i)
        {
            addresses[i] = mark_chunk(chunks.emplace_back(chunkBytes, chunkAlignment, resource), i);
        }
        const auto capacity = chunks.capacity();
        const bool wasInline = chunks.is_inline();
        REQUIRE(wasInline == (initialSize <= 4));
        REQUIRE((initialSize == capacity) == (initialSize != 1));

        // 只让新 Chunk 的 PMR 申请失败。SmallVector 的描述对象存储由 std::allocator 管理。
        resource.fail_next_allocation();
        REQUIRE_THROWS_AS(chunks.emplace_back(chunkBytes, chunkAlignment, resource), std::bad_alloc);

        CHECK(chunks.capacity() == capacity);
        CHECK(chunks.is_inline() == wasInline);
        CHECK(resource.allocate_calls == initialSize + 1);
        CHECK(resource.successful_allocations == initialSize);
        CHECK(resource.outstanding_allocations == initialSize);
        CHECK(resource.outstanding_bytes == initialSize * chunkBytes);
        REQUIRE(resource.deallocate_calls == 0);
        CHECK_FALSE(resource.invalid_deallocation);
        check_chunks(chunks, std::span(addresses).first(initialSize));

        addresses[initialSize] = mark_chunk(
            chunks.emplace_back(chunkBytes, chunkAlignment, resource), initialSize);
        check_chunks(chunks, std::span(addresses).first(initialSize + 1));
        CHECK(chunks.is_inline() == (initialSize < 4));
        CHECK(resource.allocate_calls == initialSize + 2);
        CHECK(resource.deallocate_calls == 0);
    }
    check_released(resource, initialSize + 1);
}

}

TEST_CASE("PoolChunk owns and returns the original allocation", "[pool_chunk]")
{
    TrackingResource resource;
    {
        PoolChunk chunk(chunkBytes, chunkAlignment, resource);
        const auto& view = chunk;
        REQUIRE(chunk.data() != nullptr);
        CHECK(view.data() == chunk.data());
        CHECK(view.bytes() == chunkBytes);
        CHECK(view.alignment() == chunkAlignment);
        CHECK(resource.owns(view.data(), chunkBytes, chunkAlignment));
        CHECK(resource.allocate_calls == 1);
        CHECK(resource.successful_allocations == 1);
        CHECK(resource.outstanding_allocations == 1);
        CHECK(resource.outstanding_bytes == chunkBytes);
        CHECK(resource.deallocate_calls == 0);
    }
    check_released(resource, 1);
}

TEST_CASE("PoolChunk honors alignment for byte counts without rounding", "[pool_chunk]")
{
    TrackingResource resource;
    constexpr std::size_t alignments[] = {1, 8, 16, 32, 64, 128};
    for (auto alignment : alignments)
    {
        CAPTURE(alignment);
        const PoolChunk chunk(chunkBytes, alignment, resource);
        REQUIRE(chunk.data() != nullptr);
        CHECK(reinterpret_cast<std::uintptr_t>(chunk.data()) % alignment == 0);
        CHECK(resource.owns(chunk.data(), chunkBytes, alignment));
    }
    CHECK(resource.allocate_calls == 6);
    check_released(resource, 6);
}

TEST_CASE("PoolChunk rejects invalid requests before calling upstream", "[pool_chunk]")
{
    TrackingResource resource;
    CHECK_THROWS_AS(PoolChunk(0, 8, resource), std::invalid_argument);
    CHECK_THROWS_AS(PoolChunk(37, 0, resource), std::invalid_argument);
    CHECK_THROWS_AS(PoolChunk(37, 3, resource), std::invalid_argument);
    CHECK(resource.allocate_calls == 0);
    check_released(resource, 0);
}

TEST_CASE("PoolChunk propagates upstream allocation failure", "[pool_chunk]")
{
    TrackingResource resource;
    resource.fail_next_allocation();
    REQUIRE_THROWS_AS(PoolChunk(chunkBytes, chunkAlignment, resource), std::bad_alloc);
    CHECK(resource.allocate_calls == 1);
    check_released(resource, 0);
}

TEST_CASE("PoolChunk move construction transfers storage and empties the source", "[pool_chunk]")
{
    TrackingResource resource;
    {
        PoolChunk source(chunkBytes, chunkAlignment, resource);
        const auto* address = mark_chunk(source, 0);
        PoolChunk owner(std::move(source));
        check_empty(source);
        check_chunk(owner, address, 0);
        CHECK(resource.owns(owner.data(), chunkBytes, chunkAlignment));
        CHECK(resource.allocate_calls == 1);
        CHECK(resource.deallocate_calls == 0);
    }
    check_released(resource, 1);
}

TEST_CASE("PoolChunk move assignment releases storage through its original upstream", "[pool_chunk]")
{
    TrackingResource sourceResource;
    TrackingResource targetResource;
    {
        PoolChunk source(chunkBytes, chunkAlignment, sourceResource);
        PoolChunk target(19, 8, targetResource);
        const auto* address = mark_chunk(source, 0);

        auto& result = (target = std::move(source));
        CHECK(&result == &target);
        check_empty(source);
        check_chunk(target, address, 0);
        check_released(targetResource, 1);
        CHECK(sourceResource.owns(target.data(), chunkBytes, chunkAlignment));
        CHECK(sourceResource.allocate_calls == 1);
        CHECK(targetResource.allocate_calls == 1);
        CHECK(sourceResource.deallocate_calls == 0);
    }
    check_released(targetResource, 1);
    check_released(sourceResource, 1);
}

TEST_CASE("PoolChunk move assignment accepts empty targets and sources", "[pool_chunk]")
{
    TrackingResource resource;
    {
        PoolChunk source(chunkBytes, chunkAlignment, resource);
        const auto* address = mark_chunk(source, 0);
        PoolChunk owner(std::move(source));

        source = std::move(owner);
        check_empty(owner);
        check_chunk(source, address, 0);
        CHECK(resource.allocate_calls == 1);
        CHECK(resource.deallocate_calls == 0);

        source = std::move(owner);
        check_empty(source);
        check_empty(owner);
        check_released(resource, 1);
    }
    check_released(resource, 1);
}

TEST_CASE("PoolChunk self move assignment preserves storage", "[pool_chunk]")
{
    TrackingResource resource;
    {
        PoolChunk chunk(chunkBytes, chunkAlignment, resource);
        const auto* address = mark_chunk(chunk, 0);
        auto& alias = chunk;
        chunk = std::move(alias);
        REQUIRE(resource.deallocate_calls == 0);
        CHECK(resource.allocate_calls == 1);
        check_chunk(chunk, address, 0);
    }
    check_released(resource, 1);
}

TEST_CASE("PoolChunk storage stays at the same address across std::vector growth", "[pool_chunk]")
{
    TrackingResource resource;
    {
        std::vector<PoolChunk> chunks;
        std::array<const std::byte*, 3> addresses{};
        for (std::size_t i = 0; i < addresses.size(); ++i)
        {
            addresses[i] = mark_chunk(chunks.emplace_back(chunkBytes, chunkAlignment, resource), i);
        }

        const auto oldCapacity = chunks.capacity();
        chunks.reserve(oldCapacity + 1);
        CHECK(chunks.capacity() > oldCapacity);
        CHECK(resource.allocate_calls == addresses.size());
        REQUIRE(resource.deallocate_calls == 0);
        check_chunks(chunks, addresses);
    }
    check_released(resource, 3);
}

TEST_CASE("PoolChunk ownership survives SmallVector growth, reserve, clear and destruction",
          "[pool_chunk][small_vector]")
{
    TrackingResource firstResource;
    TrackingResource secondResource;
    {
        SmallVector<PoolChunk, 4> chunks;
        std::array<const std::byte*, 9> addresses{};
        for (std::size_t i = 0; i < addresses.size(); ++i)
        {
            auto& resource = i % 2 == 0 ? firstResource : secondResource;
            const auto oldCapacity = chunks.capacity();
            addresses[i] = mark_chunk(chunks.emplace_back(chunkBytes, chunkAlignment, resource), i);
            CHECK(chunks.is_inline() == (i < 4));
            if (i == 4 || i == 8)
            {
                CHECK(oldCapacity == i);
                CHECK(chunks.capacity() > oldCapacity);
            }
            REQUIRE(firstResource.deallocate_calls == 0);
            REQUIRE(secondResource.deallocate_calls == 0);
            check_chunks(chunks, std::span(addresses).first(i + 1));
        }

        const auto newCapacity = chunks.capacity() + 3;
        chunks.reserve(newCapacity);
        CHECK(chunks.capacity() >= newCapacity);
        CHECK(firstResource.allocate_calls == 5);
        CHECK(secondResource.allocate_calls == 4);
        REQUIRE(firstResource.deallocate_calls == 0);
        REQUIRE(secondResource.deallocate_calls == 0);
        check_chunks(chunks, addresses);

        chunks.clear();
        CHECK(chunks.empty());
        check_released(firstResource, 5);
        check_released(secondResource, 4);

        chunks.emplace_back(chunkBytes, chunkAlignment, secondResource);
        CHECK(secondResource.outstanding_allocations == 1);
    }
    check_released(firstResource, 5);
    check_released(secondResource, 5);
}

TEST_CASE("PoolChunk allocation failure preserves SmallVector with inline space",
          "[pool_chunk][small_vector][exception]")
{
    check_small_vector_allocation_failure(1);
}

TEST_CASE("PoolChunk allocation failure rolls back SmallVector inline to heap growth",
          "[pool_chunk][small_vector][exception]")
{
    check_small_vector_allocation_failure(4);
}

TEST_CASE("PoolChunk allocation failure rolls back SmallVector heap to heap growth",
          "[pool_chunk][small_vector][exception]")
{
    check_small_vector_allocation_failure(8);
}
