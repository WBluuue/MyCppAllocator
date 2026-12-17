#pragma once

#include<algorithm>
#include<bit>
#include<cassert>
#include<cstddef>

namespace mycppallocator::detail
{

inline constexpr std::size_t step=8;
inline constexpr std::size_t max_size=512;
inline constexpr std::size_t count=max_size/step;
inline constexpr std::size_t max_alignment=64;

// Alignment must be a nonzero power of two.
constexpr std::size_t index(std::size_t bytes,std::size_t alignment=alignof(std::max_align_t)) noexcept
{
    assert(std::has_single_bit(alignment));
    if(bytes>max_size || alignment>max_alignment)
    {
        // using non-pooled strategy
        return count;
    }

    bytes=std::max(bytes,std::size_t{1});
    alignment=std::max(alignment,step);

    const auto block_size=(bytes+alignment-1)&~(alignment-1);
    return (block_size>>3)-1;
}

constexpr std::size_t block_size(std::size_t i) noexcept
{
    assert(i<count);
    return (i+1)*step;
}

constexpr std::size_t pool_alignment(std::size_t i) noexcept
{
    const auto size=block_size(i);
    return std::min(size&(-size),max_alignment);
}

}
