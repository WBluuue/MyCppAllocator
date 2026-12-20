#pragma once

#include<mycppallocator/detail/pool_chunk.hpp>
#include<mycppallocator/detail/size_class.hpp>
//#include<mycppallocator/fixed_block_pool.hpp>
#include<mycppallocator/detail/page_pool.hpp>

#include<array>
#include<cstddef>
#include<memory_resource>
#include<utility>
#include<algorithm>
#include<vector>
#include<cassert>

namespace mycppallocator
{

class SizeClassAllocator
{
private:
    std::pmr::memory_resource* const upstream_;
    std::array<detail::PagePool,detail::count> pools_;
    std::vector<detail::PoolChunk> large_blocks_;

    // template<std::size_t... I>
    // SizeClassAllocator( std::pmr::memory_resource& upstream,
    //                     std::index_sequence<I...>)
    //     :upstream_(&upstream),
    //      pools_{FixedBlockPool{detail::block_size(I),
    //             detail::pool_alignment(I),
    //             std::max(std::size_t{16},4096/detail::block_size(I)),
    //             upstream,
    //             CapacityPolicy::Growable}...}
    // {}

    template<std::size_t... I>
    SizeClassAllocator( std::pmr::memory_resource& upstream,
                        std::index_sequence<I...>)
        :upstream_(&upstream),
         pools_{detail::PagePool{detail::block_size(I),upstream}...}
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

        if(i!=detail::count)
        {
            return pools_[i].allocate();
        }

        bytes=std::max(bytes,std::size_t{1});
        large_blocks_.emplace_back(bytes,alignment,*upstream_);
        return large_blocks_.back().data();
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
        if(i!=detail::count)
        {
            pools_[i].deallocate(ptr);
            return;
        }

        for(auto& block:large_blocks_)
        {
            if(block.data()!=ptr)
            {
                continue;
            }
            assert(block.bytes()==std::max(bytes,std::size_t{1}));
            assert(block.alignment()==alignment);
            if(&block!=&large_blocks_.back())
            {
                block=std::move(large_blocks_.back());
            }
            large_blocks_.pop_back();
            return;
        }
        assert(false && "Unpooled pointer does not belong to this allocator");
    }

    void release() noexcept
    {
        for(auto& pool:pools_)
        {
            pool.release();
        }
        large_blocks_.clear();
    }
};

}
