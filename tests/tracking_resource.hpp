#pragma once

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <memory_resource>
#include <new>

namespace test_support
{

class TrackingResource : public std::pmr::memory_resource
{
private:
    struct Allocation
    {
        void* data = nullptr;
        std::size_t bytes = 0;
        std::size_t alignment = 0;
    };

    // 固定记录槽先于上游分配取得，登记和释放都不需要再次分配。
    std::array<Allocation, 16> live_{};
    std::size_t fail_on_call_ = 0;

    void return_storage(Allocation& allocation) noexcept
    {
        std::pmr::new_delete_resource()->deallocate(
            allocation.data, allocation.bytes, allocation.alignment);
        --outstanding_allocations;
        outstanding_bytes -= allocation.bytes;
        allocation = {};
    }

    void* do_allocate(std::size_t bytes, std::size_t alignment) override
    {
        if (++allocate_calls == fail_on_call_)
        {
            throw std::bad_alloc();
        }

        for (auto& allocation : live_)
        {
            if (allocation.data == nullptr)
            {
                auto* data = std::pmr::new_delete_resource()->allocate(bytes, alignment);
                allocation = {data, bytes, alignment};
                ++successful_allocations;
                ++outstanding_allocations;
                outstanding_bytes += bytes;
                return data;
            }
        }
        throw std::bad_alloc();
    }

    void do_deallocate(void* data, std::size_t bytes, std::size_t alignment) noexcept override
    {
        ++deallocate_calls;
        for (auto& allocation : live_)
        {
            if (allocation.data != nullptr && allocation.data == data)
            {
                if (allocation.bytes != bytes || allocation.alignment != alignment)
                {
                    invalid_deallocation = true;
                }
                return_storage(allocation);
                return;
            }
        }
        invalid_deallocation = true;
    }

    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
    {
        return this == &other;
    }

public:
    std::size_t allocate_calls = 0;
    std::size_t successful_allocations = 0;
    std::size_t deallocate_calls = 0;
    std::size_t outstanding_allocations = 0;
    std::size_t outstanding_bytes = 0;
    bool invalid_deallocation = false;

    TrackingResource() = default;
    TrackingResource(const TrackingResource&) = delete;
    TrackingResource& operator=(const TrackingResource&) = delete;

    ~TrackingResource() override
    {
        // 即使被测代码或测试断言失败，测试资源仍负责清理剩余记录。
        for (auto& allocation : live_)
        {
            if (allocation.data != nullptr)
            {
                return_storage(allocation);
            }
        }
    }

    void fail_next_allocation() noexcept
    {
        fail_allocation_after(0);
    }

    void fail_allocation_after(std::size_t calls) noexcept
    {
        fail_on_call_ = allocate_calls + calls + 1;
    }

    bool owns(const void* data, std::size_t bytes, std::size_t alignment) const noexcept
    {
        for (const auto& allocation : live_)
        {
            if (allocation.data != nullptr && allocation.data == data)
            {
                return allocation.bytes == bytes && allocation.alignment == alignment;
            }
        }
        return false;
    }
};

inline void check_released(const TrackingResource& resource, std::size_t expected)
{
    CHECK(resource.successful_allocations == expected);
    CHECK(resource.deallocate_calls == expected);
    CHECK(resource.outstanding_allocations == 0);
    CHECK(resource.outstanding_bytes == 0);
    CHECK_FALSE(resource.invalid_deallocation);
}

}
