#pragma once

#include<mycppallocator/size_class_allocator.hpp>

#include<cstddef>
#include<memory_resource>
#include<mutex>

namespace mycppallocator
{

class MultiThreadAllocator
{
private:
    std::mutex mutex_;
    SizeClassAllocator allocator_;

public:
    explicit MultiThreadAllocator(
        std::pmr::memory_resource& upstream=*std::pmr::new_delete_resource())
        :allocator_(upstream)
    {}

    MultiThreadAllocator(const MultiThreadAllocator&)=delete;
    MultiThreadAllocator& operator=(const MultiThreadAllocator&)=delete;
    MultiThreadAllocator(MultiThreadAllocator&&)=delete;
    MultiThreadAllocator& operator=(MultiThreadAllocator&&)=delete;

    void* allocate(std::size_t bytes,
                   std::size_t alignment=alignof(std::max_align_t))
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return allocator_.allocate(bytes,alignment);
    }

    void deallocate(void* ptr,
                    std::size_t bytes,
                    std::size_t alignment=alignof(std::max_align_t)) noexcept
    {
        std::lock_guard<std::mutex> lock(mutex_);
        allocator_.deallocate(ptr,bytes,alignment);
    }

    void release() noexcept
    {
        std::lock_guard<std::mutex> lock(mutex_);
        allocator_.release();
    }
};

}
