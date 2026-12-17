#pragma once

#include<mycppallocator/detail/pool_chunk.hpp>
#include<mycppallocator/small_vector.hpp>

#include<bit>
#include<cstddef>
#include<limits>
#include<memory_resource>
#include<new>
#include<stdexcept>

namespace mycppallocator
{

namespace detail
{

inline constexpr std::size_t arena_slab_size_limit=
    (std::numeric_limits<std::ptrdiff_t>::digits < std::numeric_limits<std::size_t>::digits)
        ? static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max())
        : std::numeric_limits<std::size_t>::max();

constexpr std::size_t grow_arena_slab_size(std::size_t slabSize) noexcept
{
    return slabSize>arena_slab_size_limit/2?arena_slab_size_limit:slabSize*2;
}

}

class ArenaAllocator
{
private:
    const std::size_t initial_slab_size_;
    std::size_t next_slab_size_;
    std::pmr::memory_resource* const upstream_;
    SmallVector<detail::PoolChunk,4> slabs_;
    SmallVector<detail::PoolChunk,4> large_slabs_;
    std::byte* cursor_{nullptr};
    std::byte* end_{nullptr};

    void* try_allocate(std::size_t bytes,std::size_t alignment) noexcept
    {
        if(cursor_==end_)
        {
            return nullptr;
        }

        const auto address=reinterpret_cast<std::size_t>(cursor_);
        const std::size_t remainder=address%alignment;
        const std::size_t padding=remainder==0?0:alignment-remainder;
        const auto remaining=static_cast<std::size_t>(end_-cursor_);
        if(padding>remaining || bytes>remaining-padding)
        {
            return nullptr;
        }

        auto* storage=cursor_+padding;
        cursor_=storage+bytes;
        return storage;
    }

public:
    explicit ArenaAllocator(std::size_t initialSlabSize=4096,
                            std::pmr::memory_resource& upstream=*std::pmr::new_delete_resource())
        :initial_slab_size_(initialSlabSize),next_slab_size_(initial_slab_size_),upstream_(&upstream)
    {
        if(initialSlabSize==0)
        {
            throw std::invalid_argument("ArenaAllocator: slab size must be positive");
        }
        if(initialSlabSize>detail::arena_slab_size_limit)
        {
            throw std::length_error("ArenaAllocator: slab size exceeds ptrdiff_t");
        }
    }

    ArenaAllocator(const ArenaAllocator&)=delete;
    ArenaAllocator& operator=(const ArenaAllocator&)=delete;
    ArenaAllocator(ArenaAllocator&&)=delete;
    ArenaAllocator& operator=(ArenaAllocator&&)=delete;

    void* allocate(std::size_t bytes,std::size_t alignment=alignof(std::max_align_t))
    {
        if(bytes==0)
        {
            throw std::invalid_argument("ArenaAllocator: byte count must be positive");
        }
        if(!std::has_single_bit(alignment))
        {
            throw std::invalid_argument("ArenaAllocator: alignment must be a power of two");
        }
        if(bytes>detail::arena_slab_size_limit)
        {
            throw std::bad_alloc{};
        }

        if(bytes>next_slab_size_)
        {
            auto& slab=large_slabs_.emplace_back(bytes,alignment,*upstream_);
            return slab.data();
        }
        if(auto* storage=try_allocate(bytes,alignment))
        {
            return storage;
        }

        auto& slab=slabs_.emplace_back(next_slab_size_,alignment,*upstream_);
        cursor_=slab.data();
        end_=cursor_+slab.bytes();

        next_slab_size_=detail::grow_arena_slab_size(next_slab_size_);

        return try_allocate(bytes,alignment);
    }

    void reset() noexcept
    {
        if(slabs_.empty())
        {
            release();
            return;
        }

        cursor_=nullptr;
        end_=nullptr;

        large_slabs_.clear();
        while(slabs_.size()>1)
        {
            slabs_.pop_back();
        }

        auto& slab=slabs_.front();
        cursor_=slab.data();
        end_=cursor_+slab.bytes();
        next_slab_size_=detail::grow_arena_slab_size(initial_slab_size_);
    }

    void release() noexcept
    {
        cursor_=nullptr;
        end_=nullptr;

        slabs_.clear();
        large_slabs_.clear();

        next_slab_size_=initial_slab_size_;
    }
};

}
