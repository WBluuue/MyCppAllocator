#pragma once

#include<mycppallocator/detail/size_class.hpp>
#include<mycppallocator/fixed_block_pool.hpp>

#include<array>
#include<cstddef>
#include<memory_resource>
#include<utility>
#include<algorithm>
#include<new>
#include<cassert>

namespace mycppallocator
{

class SizeClassAllocator
{
private:
    std::array<FixedBlockPool,detail::count> pools_;

    template<std::size_t... I>
    SizeClassAllocator( std::pmr::memory_resource& upstream,
                        std::index_sequence<I...>)
        :pools_{FixedBlockPool{detail::block_size(I),
                detail::pool_alignment(I),
                std::max(std::size_t{16},4096/detail::block_size(I)),
                upstream,
                CapacityPolicy::Growable}...}
    {}

public:
    explicit SizeClassAllocator(std::pmr::memory_resource& upstream=*std::pmr::new_delete_resource())
        :SizeClassAllocator(upstream,
                            std::make_index_sequence<detail::count>{})
    {}

    SizeClassAllocator(const SizeClassAllocator&)=delete;
    SizeClassAllocator& operator=(const SizeClassAllocator&)=delete;
    SizeClassAllocator(SizeClassAllocator&&)=delete;
    SizeClassAllocator& operator=(SizeClassAllocator&&)=delete;

public:
    void* allocate( std::size_t bytes,
                    std::size_t alignment=alignof(std::max_align_t))
    {
        const auto i=detail::index(bytes,alignment);

        // use non-pooled strategy
        if(i==detail::count)
        {
            throw std::bad_alloc{};
        }
        
        return pools_[i].allocate();
    }

    void deallocate(void* ptr,
                    std::size_t bytes,
                    std::size_t alignment=alignof(std::max_align_t)) noexcept
    {
        if(ptr==nullptr)
        {
            return ;
        }

        const auto i=detail::index(bytes,alignment);
        assert(i<detail::count);
        pools_[i].deallocate(ptr);
    }
};

}
