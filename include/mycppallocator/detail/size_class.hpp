#pragma once

#include<algorithm>
#include<bit>
#include<cassert>
#include<cstddef>
#include<array>
#include<cstdint>

namespace mycppallocator::detail
{

inline constexpr std::size_t step=8;
inline constexpr std::size_t max_size=512;
inline constexpr std::size_t max_alignment=64;

inline constexpr std::array<std::size_t,20> size_classes
{
    8,16,24,32,
    40,48,56,64,
    80,96,112,128,
    160,192,224,256,
    320,384,448,512
};

inline constexpr std::size_t count=size_classes.size();

inline constexpr auto index_table=[]
{
    std::array<std::uint8_t,max_size/step> table{};

    for(std::size_t i=0,j=0;i<table.size();i++)
    {
        const auto size=(i+1)*step;

        while(size_classes[j]<size)
        {
            j++;
        }

        table[i]=static_cast<std::uint8_t>(j);
    }

    return table;
}();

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

    const auto align_size=(bytes+alignment-1)&~(alignment-1);
    return index_table[(align_size>>3)-1];
}

constexpr std::size_t block_size(std::size_t i) noexcept
{
    assert(i<count);
    return size_classes[i];
}

constexpr std::size_t pool_alignment(std::size_t i) noexcept
{
    const auto size=block_size(i);
    return std::min(size&(-size),max_alignment);
}

}
