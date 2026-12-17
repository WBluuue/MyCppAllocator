#pragma once

#include<mycppallocator/detail/pool_chunk.hpp>
#include<mycppallocator/small_vector.hpp>

#include<algorithm>
#include<bit>
#include<cstddef>
#include<limits>
#include<memory>
#include<memory_resource>
#include<new>
#include<stdexcept>

namespace mycppallocator
{

enum class CapacityPolicy
{
    Fixed,
    Growable
};

class FixedBlockPool
{
private:
    struct FreeNode
    {
        FreeNode* next;
    };

    std::size_t block_size_;
    std::size_t alignment_;     //power of 2
    std::size_t stride_;
    std::size_t blocks_per_chunk_;

    // The caller keeps the upstream alive until the pool is destroyed.
    std::pmr::memory_resource* const upstream_;
    const CapacityPolicy policy_;
    SmallVector<detail::PoolChunk,4> chunks_;
    std::size_t next_chunk_index_{0};
    std::byte* cursor_{nullptr};
    std::byte* end_{nullptr};
    FreeNode* free_head_{nullptr};

    std::size_t chunk_count_limit() const noexcept
    {
        using Alloc=std::allocator<detail::PoolChunk>;
        const auto metadataLimit=std::allocator_traits<Alloc>::max_size(Alloc{});
        const auto blockLimit=std::numeric_limits<std::size_t>::max()/blocks_per_chunk_;
        return std::min(metadataLimit,blockLimit);
    }

    void append_chunk()
    {
        if(chunks_.size()==chunk_count_limit())
        {
            throw std::length_error("FixedBlockPool: chunk count exceeds capacity limit");
        }
        chunks_.emplace_back(chunk_bytes(),alignment_,*upstream_);
    }

    void activate_next_chunk() noexcept
    {
        auto& chunk=chunks_[next_chunk_index_];
        cursor_=chunk.data();
        end_=cursor_+chunk.bytes();
        ++next_chunk_index_;
    }

    void* allocate_slow()
    {
        if(next_chunk_index_==chunks_.size())
        {
            if(!chunks_.empty() && policy_==CapacityPolicy::Fixed)
            {
                throw std::bad_alloc{};
            }
            append_chunk();
        }

        activate_next_chunk();
        auto* block=cursor_;
        cursor_+=stride_;
        return block;
    }

public:
    FixedBlockPool(std::size_t blockSize,std::size_t alignment,std::size_t blocksPerChunk,
                   std::pmr::memory_resource& upstream=*std::pmr::new_delete_resource(),
                   CapacityPolicy policy=CapacityPolicy::Fixed)
        :block_size_(blockSize),blocks_per_chunk_(blocksPerChunk),upstream_(&upstream),policy_(policy)
    {
        if(blockSize==0)
        {
            throw std::invalid_argument("FixedBlockPool: block size must be positive");
        }
        if(!std::has_single_bit(alignment))
        {
            throw std::invalid_argument("FixedBlockPool: alignment must be a power of two");
        }
        if(blocksPerChunk==0)
        {
            throw std::invalid_argument("FixedBlockPool: blocks per chunk must be positive");
        }
        if(policy!=CapacityPolicy::Fixed && policy!=CapacityPolicy::Growable)
        {
            throw std::invalid_argument("FixedBlockPool: invalid capacity policy");
        }

        alignment_=std::max(alignment,alignof(FreeNode));
        const std::size_t minimumSize=std::max(blockSize,sizeof(FreeNode));
        const std::size_t remainder=minimumSize%alignment_;
        const std::size_t padding=remainder==0?0:alignment_-remainder;
        constexpr std::size_t limit=std::numeric_limits<std::size_t>::max();
        if(padding>limit-minimumSize)
        {
            throw std::length_error("FixedBlockPool: stride exceeds size_t");
        }

        stride_=minimumSize+padding;
        if(blocks_per_chunk_>limit/stride_)
        {
            throw std::length_error("FixedBlockPool: chunk byte count exceeds size_t");
        }
    }

    FixedBlockPool(const FixedBlockPool&)=delete;
    FixedBlockPool& operator=(const FixedBlockPool&)=delete;
    FixedBlockPool(FixedBlockPool&&)=delete;
    FixedBlockPool& operator=(FixedBlockPool&&)=delete;

    void* allocate()
    {
        if(free_head_!=nullptr)
        {
            auto* node=free_head_;
            free_head_=node->next;
            void* block=node;
            std::destroy_at(node);
            return block;
        }

        if(cursor_!=end_)
        {
            auto* block=cursor_;
            cursor_+=stride_;
            return block;
        }

        return allocate_slow();
    }

    // Rely on the caller to pass an outstanding block start from this pool
    // and to finish any required user object destruction before returning it.
    void deallocate(void* p) noexcept
    {
        if(p!=nullptr)
        {
            free_head_=std::construct_at(static_cast<FreeNode*>(p),FreeNode{free_head_});
        }
    }

    void reserve_blocks(std::size_t n)
    {
        if(n<=capacity_blocks())
        {
            return;
        }

        const std::size_t required=n/blocks_per_chunk_+(n%blocks_per_chunk_!=0);
        if(required>chunk_count_limit())
        {
            throw std::length_error("FixedBlockPool: reserve exceeds capacity limit");
        }

        const std::size_t oldSize=chunks_.size();
        chunks_.reserve(required);
        try
        {
            while(chunks_.size()<required)
            {
                append_chunk();
            }
        }
        catch(...)
        {
            while(chunks_.size()>oldSize)
            {
                chunks_.pop_back();
            }
            throw;
        }
    }

    // Finish any required user object destruction before invalidating all blocks.
    void release() noexcept
    {
        free_head_=nullptr;
        cursor_=nullptr;
        end_=nullptr;
        next_chunk_index_=0;
        chunks_.clear();
    }

    std::size_t capacity_blocks() const noexcept { return chunks_.size()*blocks_per_chunk_; }

    std::size_t chunk_count() const noexcept { return chunks_.size(); }

    std::size_t block_size() const noexcept { return block_size_; }

    std::size_t alignment() const noexcept { return alignment_; }

    std::size_t stride() const noexcept { return stride_; }

    std::size_t blocks_per_chunk() const noexcept { return blocks_per_chunk_; }

    std::size_t chunk_bytes() const noexcept { return stride_*blocks_per_chunk_; }
};

}
