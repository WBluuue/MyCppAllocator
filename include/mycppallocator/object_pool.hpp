#pragma once

#include<mycppallocator/fixed_block_pool.hpp>

#include<concepts>
#include<cstddef>
#include<memory>
#include<memory_resource>
#include<type_traits>
#include<utility>

namespace mycppallocator
{

template<typename T>
class ObjectPool
{
private:
    FixedBlockPool pool_;

public:
    explicit ObjectPool(std::size_t blocksPerChunk,
                        std::pmr::memory_resource& upstream=*std::pmr::new_delete_resource(),
                        CapacityPolicy policy=CapacityPolicy::Fixed)
        :pool_(sizeof(T),alignof(T),blocksPerChunk,upstream,policy)
    {}

    ~ObjectPool()=default;

    ObjectPool(const ObjectPool&)=delete;
    ObjectPool& operator=(const ObjectPool&)=delete;
    ObjectPool(ObjectPool&&)=delete;
    ObjectPool& operator=(ObjectPool&&)=delete;

    template<typename... Args>
    T* create(Args&&... args)
    {
        void* storage=pool_.allocate();
        try
        {
            return std::construct_at(static_cast<T*>(storage),std::forward<Args>(args)...);
        }
        catch(...)
        {
            pool_.deallocate(storage);
            throw;
        }
    }

    void destroy(T* ptr) noexcept
    {
        void* storage=ptr;
        std::destroy_at(ptr);
        pool_.deallocate(storage);
    }

    void reserve_objects(std::size_t n)
    {
        pool_.reserve_blocks(n);
    }

    void release() noexcept
    {
        pool_.release();
    }
};

}
