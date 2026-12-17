#include "tracking_resource.hpp"

#include <mycppallocator/object_pool.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <stdexcept>
#include <utility>

namespace
{

using mycppallocator::CapacityPolicy;
using mycppallocator::ObjectPool;
using test_support::check_released;
using test_support::TrackingResource;

struct LifetimeCounts
{
    int constructed = 0;
    int destroyed = 0;
};

struct TrackedValue
{
    LifetimeCounts& counts;
    int value;

    TrackedValue(LifetimeCounts& counts, int value) : counts(counts), value(value)
    {
        ++counts.constructed;
    }

    TrackedValue(const TrackedValue&) = delete;
    TrackedValue(TrackedValue&&) = delete;

    ~TrackedValue() { ++counts.destroyed; }
};

struct ForwardedValue
{
    int value;
    bool moved;

    explicit ForwardedValue(int& arg) : value(arg), moved(false) { ++arg; }
    explicit ForwardedValue(int&& arg) : value(arg), moved(true) {}
};

struct alignas(128) AlignedValue
{
    int value;
    explicit AlignedValue(int value) : value(value) {}
};

struct ConstructorError
{};

struct ThrowingValue
{
    TrackedValue member;
    LifetimeCounts& counts;

    ThrowingValue(LifetimeCounts& counts, LifetimeCounts& memberCounts, int value)
        : member(memberCounts, value), counts(counts)
    {
        if (value < 0)
        {
            throw ConstructorError{};
        }
        ++counts.constructed;
    }

    ~ThrowingValue() { ++counts.destroyed; }
};

}

TEST_CASE("ObjectPool constructs and destroys immovable objects and reuses their blocks",
          "[object_pool]")
{
    LifetimeCounts counts;
    TrackingResource resource;
    {
        ObjectPool<TrackedValue> pool(2, resource);
        CHECK(resource.allocate_calls == 0);

        auto* first = pool.create(counts, 17);
        const void* address = first;
        CHECK(first->value == 17);
        CHECK(counts.constructed == 1);
        CHECK(counts.destroyed == 0);
        pool.destroy(first);
        CHECK(counts.destroyed == 1);

        auto* second = pool.create(counts, 29);
        CHECK(static_cast<const void*>(second) == address);
        CHECK(second->value == 29);
        CHECK(counts.constructed == 2);
        CHECK(counts.destroyed == 1);
        CHECK(resource.allocate_calls == 1);
        CHECK(resource.deallocate_calls == 0);
        pool.destroy(second);
    }
    CHECK(counts.constructed == 2);
    CHECK(counts.destroyed == 2);
    check_released(resource, 1);
}

TEST_CASE("ObjectPool preserves lvalue and rvalue constructor arguments", "[object_pool]")
{
    ObjectPool<ForwardedValue> pool(2);

    int input = 7;
    auto* lvalue = pool.create(input);
    CHECK(lvalue->value == 7);
    CHECK_FALSE(lvalue->moved);
    CHECK(input == 8);
    pool.destroy(lvalue);

    auto* rvalue = pool.create(19);
    CHECK(rvalue->value == 19);
    CHECK(rvalue->moved);
    pool.destroy(rvalue);
}

TEST_CASE("ObjectPool can construct a move-only object", "[object_pool]")
{
    ObjectPool<std::unique_ptr<int>> pool(1);
    auto source = std::make_unique<int>(37);
    auto* address = source.get();
    auto* object = pool.create(std::move(source));
    CHECK_FALSE(source);
    CHECK(object->get() == address);
    CHECK(**object == 37);
    pool.destroy(object);
}

TEST_CASE("ObjectPool preserves alignment and live object values across chunks", "[object_pool]")
{
    TrackingResource resource;
    {
        ObjectPool<AlignedValue> pool(2, resource, CapacityPolicy::Growable);
        auto* first = pool.create(11);
        auto* second = pool.create(22);
        auto* third = pool.create(33);
        const std::array objects{first, second, third};
        for (const auto* object : objects)
        {
            CHECK(reinterpret_cast<std::uintptr_t>(object) % alignof(AlignedValue) == 0);
        }
        CHECK(resource.owns(first, 2 * sizeof(AlignedValue), alignof(AlignedValue)));
        CHECK(resource.owns(third, 2 * sizeof(AlignedValue), alignof(AlignedValue)));
        CHECK(first != second);
        CHECK(first != third);
        CHECK(second != third);
        CHECK(first->value == 11);
        CHECK(second->value == 22);
        CHECK(third->value == 33);
        CHECK(resource.allocate_calls == 2);
        for (auto* object : objects)
        {
            pool.destroy(object);
        }
    }
    check_released(resource, 2);
}

TEST_CASE("ObjectPool keeps its full fixed capacity after repeated constructor failures",
          "[object_pool][exception]")
{
    LifetimeCounts counts;
    LifetimeCounts memberCounts;
    TrackingResource resource;
    {
        ObjectPool<ThrowingValue> pool(3, resource);
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            CAPTURE(attempt);
            REQUIRE_THROWS_AS(pool.create(counts, memberCounts, -1), ConstructorError);
        }
        CHECK(resource.allocate_calls == 1);
        CHECK(resource.deallocate_calls == 0);
        CHECK(counts.constructed == 0);
        CHECK(counts.destroyed == 0);
        // 构造失败时只有已完成构造的成员由 C++ 自动清理。
        CHECK(memberCounts.constructed == 8);
        CHECK(memberCounts.destroyed == 8);

        std::array objects{pool.create(counts, memberCounts, 0),
                           pool.create(counts, memberCounts, 1),
                           pool.create(counts, memberCounts, 2)};
        CHECK(objects[0] != objects[1]);
        CHECK(objects[0] != objects[2]);
        CHECK(objects[1] != objects[2]);
        CHECK_THROWS_AS(pool.create(counts, memberCounts, 3), std::bad_alloc);
        CHECK(resource.allocate_calls == 1);
        CHECK(counts.constructed == 3);
        CHECK(counts.destroyed == 0);
        for (std::size_t i = 0; i < objects.size(); ++i)
        {
            CHECK(objects[i]->member.value == static_cast<int>(i));
            pool.destroy(objects[i]);
        }
    }
    CHECK(counts.destroyed == 3);
    CHECK(memberCounts.constructed == 11);
    CHECK(memberCounts.destroyed == 11);
    check_released(resource, 1);
}

TEST_CASE("ObjectPool can reuse a block acquired during growing construction failure",
          "[object_pool][exception]")
{
    LifetimeCounts counts;
    LifetimeCounts memberCounts;
    TrackingResource resource;
    {
        ObjectPool<ThrowingValue> pool(1, resource, CapacityPolicy::Growable);
        auto* first = pool.create(counts, memberCounts, 41);
        CHECK_THROWS_AS(pool.create(counts, memberCounts, -1), ConstructorError);
        CHECK(resource.allocate_calls == 2);
        CHECK(resource.outstanding_allocations == 2);
        CHECK(resource.deallocate_calls == 0);
        CHECK(counts.constructed == 1);
        CHECK(counts.destroyed == 0);
        CHECK(memberCounts.destroyed == 1);

        auto* second = pool.create(counts, memberCounts, 43);
        CHECK(resource.allocate_calls == 2);
        CHECK(second != first);
        CHECK(first->member.value == 41);
        CHECK(second->member.value == 43);
        pool.destroy(second);
        pool.destroy(first);
    }
    CHECK(counts.constructed == 2);
    CHECK(counts.destroyed == 2);
    CHECK(memberCounts.constructed == 3);
    CHECK(memberCounts.destroyed == 3);
    check_released(resource, 2);
}

TEST_CASE("ObjectPool propagates upstream failure before constructing an object",
          "[object_pool][exception]")
{
    LifetimeCounts counts;
    TrackingResource resource;
    {
        ObjectPool<TrackedValue> pool(1, resource);
        resource.fail_next_allocation();
        REQUIRE_THROWS_AS(pool.create(counts, 51), std::bad_alloc);
        CHECK(resource.allocate_calls == 1);
        check_released(resource, 0);
        CHECK(counts.constructed == 0);
        CHECK(counts.destroyed == 0);

        auto* object = pool.create(counts, 53);
        CHECK(object->value == 53);
        pool.destroy(object);
        CHECK(resource.allocate_calls == 2);
        CHECK(counts.constructed == 1);
        CHECK(counts.destroyed == 1);
    }
    check_released(resource, 1);
}

TEST_CASE("ObjectPool reserve_objects prepares total fixed capacity without constructing",
          "[object_pool]")
{
    LifetimeCounts counts;
    TrackingResource resource;
    {
        ObjectPool<TrackedValue> pool(2, resource);
        pool.reserve_objects(0);
        CHECK(resource.allocate_calls == 0);
        pool.reserve_objects(5);
        pool.reserve_objects(4);
        CHECK(resource.allocate_calls == 3);
        CHECK(resource.outstanding_allocations == 3);
        CHECK(counts.constructed == 0);
        CHECK(counts.destroyed == 0);

        std::array<TrackedValue*, 6> objects{};
        for (std::size_t i = 0; i < objects.size(); ++i)
        {
            objects[i] = pool.create(counts, static_cast<int>(i));
        }
        CHECK_THROWS_AS(pool.create(counts, 6), std::bad_alloc);
        CHECK(resource.allocate_calls == 3);
        for (std::size_t i = 0; i < objects.size(); ++i)
        {
            CHECK(objects[i]->value == static_cast<int>(i));
            pool.destroy(objects[i]);
        }
    }
    CHECK(counts.constructed == 6);
    CHECK(counts.destroyed == 6);
    check_released(resource, 3);
}

TEST_CASE("ObjectPool release returns all chunks and lets the pool be used again",
          "[object_pool]")
{
    LifetimeCounts counts;
    TrackingResource resource;
    {
        ObjectPool<TrackedValue> pool(1, resource, CapacityPolicy::Growable);
        pool.reserve_objects(3);
        auto* object = pool.create(counts, 83);
        pool.destroy(object);

        // 回收全部 Chunk，包括仍未激活的两个，并保留 Growable 策略。
        pool.release();
        pool.release();
        check_released(resource, 3);
        CHECK(counts.destroyed == 1);

        auto* first = pool.create(counts, 89);
        auto* second = pool.create(counts, 97);
        CHECK(first->value == 89);
        CHECK(second->value == 97);
        CHECK(resource.allocate_calls == 5);
        pool.destroy(second);
        pool.destroy(first);
    }
    CHECK(counts.constructed == 3);
    CHECK(counts.destroyed == 3);
    check_released(resource, 5);
}
