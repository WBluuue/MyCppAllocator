#pragma once

#include<mycppallocator/multi_thread_allocator.hpp>

#include<cstddef>
#include<memory_resource>

namespace mycppallocator
{

class MultiThreadResource final:public std::pmr::memory_resource
{
private:
    MultiThreadAllocator allocator_;

    void* do_allocate(std::size_t bytes,
                      std::size_t alignment) override
    {
        return allocator_.allocate(bytes,alignment);
    }

    void do_deallocate(void* ptr,
                       std::size_t bytes,
                       std::size_t alignment) noexcept override
    {
        allocator_.deallocate(ptr,bytes,alignment);
    }

    bool do_is_equal(
        const std::pmr::memory_resource& other) const noexcept override
    {
        return this==&other;
    }

public:
    explicit MultiThreadResource(
        std::pmr::memory_resource& upstream=*std::pmr::new_delete_resource())
        :allocator_(upstream)
    {}

    void release() noexcept
    {
        allocator_.release();
    }
};

}
