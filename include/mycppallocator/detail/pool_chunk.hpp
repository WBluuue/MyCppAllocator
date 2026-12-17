#pragma once

#include<bit>
#include<cstddef>
#include<memory_resource>
#include<new>
#include<stdexcept>
#include<utility>

namespace mycppallocator::detail
{

class PoolChunk
{
private:
    // The upstream is borrowed and must outlive the allocation.
    std::pmr::memory_resource* upstream_;
    void* storage_;
    std::byte* data_;
    std::size_t bytes_;
    std::size_t alignment_;

    void release_storage() noexcept
    {
        if(storage_!=nullptr)
        {
            upstream_->deallocate(storage_,bytes_,alignment_);
        }
    }

public:
    PoolChunk(std::size_t bytes,std::size_t alignment,std::pmr::memory_resource& upstream)
        :upstream_(&upstream),bytes_(bytes),alignment_(alignment)
    {
        if(bytes==0)
        {
            throw std::invalid_argument("PoolChunk: byte count must be positive");
        }
        if(!std::has_single_bit(alignment))
        {
            throw std::invalid_argument("PoolChunk: alignment must be a power of two");
        }

        storage_=upstream_->allocate(bytes_,alignment_);
        try
        {
            // Establish the array for pointer arithmetic under the original C++20 PMR contract.
            data_=::new (storage_) std::byte[bytes_];
            if(data_==nullptr)
            {
                throw std::bad_alloc{};
            }
        }
        catch(...)
        {
            release_storage();
            throw;
        }
    }

    ~PoolChunk() noexcept
    {
        release_storage();
    }

    PoolChunk(const PoolChunk&)=delete;
    PoolChunk& operator=(const PoolChunk&)=delete;

    PoolChunk(PoolChunk&& other) noexcept
        :upstream_(std::exchange(other.upstream_,nullptr)),
         storage_(std::exchange(other.storage_,nullptr)),
         data_(std::exchange(other.data_,nullptr)),
         bytes_(std::exchange(other.bytes_,0)),
         alignment_(std::exchange(other.alignment_,0))
    {}

    PoolChunk& operator=(PoolChunk&& other) noexcept
    {
        if(this!=&other)
        {
            release_storage();
            upstream_=std::exchange(other.upstream_,nullptr);
            storage_=std::exchange(other.storage_,nullptr);
            data_=std::exchange(other.data_,nullptr);
            bytes_=std::exchange(other.bytes_,0);
            alignment_=std::exchange(other.alignment_,0);
        }
        return *this;
    }

    std::byte* data() noexcept { return data_; }

    const std::byte* data() const noexcept { return data_; }

    std::size_t bytes() const noexcept { return bytes_; }

    std::size_t alignment() const noexcept { return alignment_; }
};

}
