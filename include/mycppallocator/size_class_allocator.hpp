#pragma once

#include<mycppallocator/detail/size_class.hpp>
#include<mycppallocator/fixed_block_pool.hpp>

#include<array>
#include<cstddef>
#include<memory_resource>
#include<utility>

namespace mycppallocator
{

class SizeClassAllocator
{
private:
    std::array<FixedBlockPool,detail::count> pools_;

    template<std::size_t... I>
    SizeClassAllocator(std::pmr::memory_resource& upstream,std::index_sequence<I...>)
        :pools_{FixedBlockPool{detail::block_size(I),detail::pool_alignment(I),
                               std::max(std::size_t{16},4096/detail::block_size(I)),upstream,CapacityPolicy::Growable}...}
    {}

public:
    explicit SizeClassAllocator(std::pmr::memory_resource& upstream=*std::pmr::new_delete_resource())
        :SizeClassAllocator(upstream,std::make_index_sequence<detail::count>{})
    {}

    SizeClassAllocator(const SizeClassAllocator&)=delete;
    SizeClassAllocator& operator=(const SizeClassAllocator&)=delete;
    SizeClassAllocator(SizeClassAllocator&&)=delete;
    SizeClassAllocator& operator=(SizeClassAllocator&&)=delete;


};

}
