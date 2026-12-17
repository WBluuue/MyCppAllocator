#pragma once
#include "size_class_allocator/common/pools.hpp"
#include <memory>
namespace lab
{
enum class Policy
{
    Unique,
    Optional,
    Count,
    Bytes
};
// These controls accept only V1 pooled traces.
template <Policy P> class Variant
{
    static constexpr bool lazy = P == Policy::Unique || P == Policy::Optional;
    using Slot = std::conditional_t<P == Policy::Unique, std::unique_ptr<Fixed>, std::optional<Fixed>>;
    using Layout = std::conditional_t<lazy, std::array<Slot, sc::count>, std::array<Fixed, sc::count>>;
    Resource *const up;
    Layout pools;
    std::vector<sc::PoolChunk> unused_large;
    template <size_t... I>
    Variant(Resource &u, std::index_sequence<I...>)
        requires(!lazy)
        : up(&u), pools{Fixed{sc::block_size(I), sc::pool_alignment(I),
                              P == Policy::Count ? 64 : 4096 / sc::block_size(I), u, grow}...}
    {
    }

  public:
    explicit Variant(Resource &u)
        requires lazy
        : up(&u), pools{}
    {
    }
    explicit Variant(Resource &u)
        requires(!lazy)
        : Variant(u, std::make_index_sequence<sc::count>{})
    {
    }
    void *allocate(size_t b, size_t a)
    {
        auto i = sc::index(b, a);
        if (i == sc::count)
            throw std::bad_alloc{};
        auto &slot = pools[i];
        if constexpr (lazy)
        {
            if (!slot)
            {
                auto size = sc::block_size(i);
                if constexpr (P == Policy::Unique)
                    slot = std::make_unique<Fixed>(size, sc::pool_alignment(i), cap(size), *up, grow);
                else
                    slot.emplace(size, sc::pool_alignment(i), cap(size), *up, grow);
            }
            return slot->allocate();
        }
        else
            return slot.allocate();
    }
    void deallocate(void *p, size_t b, size_t a) noexcept
    {
        if (!p)
            return;
        auto &slot = pools[sc::index(b, a)];
        if constexpr (lazy)
            slot->deallocate(p);
        else
            slot.deallocate(p);
    }
    void release() noexcept
    {
        for (auto &slot : pools)
        {
            if constexpr (lazy)
            {
                if (slot)
                    slot->release();
            }
            else
                slot.release();
        }
    }
};
inline const vector<string> metadata = {"Array", "UniquePtrLazy", "OptionalLazy"};
inline const vector<string> policies = {"Hybrid", "FixedBytes", "FixedCount"};
template <class F> void variant(const string &name, F &&f)
{
    if (name == "Hybrid" || name == "Array" || name == "Direct")
        f.template operator()<Direct>();
    else if (name == "UniquePtrLazy")
        f.template operator()<Variant<Policy::Unique>>();
    else if (name == "OptionalLazy")
        f.template operator()<Variant<Policy::Optional>>();
    else if (name == "FixedCount")
        f.template operator()<Variant<Policy::Count>>();
    else if (name == "FixedBytes")
        f.template operator()<Variant<Policy::Bytes>>();
    else
        throw std::invalid_argument(name);
}
struct Scenario
{
    string mode, w;
    size_t n;
};
inline vector<Scenario> policy_cases()
{
    vector<Scenario> rows;
    for (string w : {"Fixed8A8", "Fixed64A8", "Fixed256A16", "Fixed512A64"})
    {
        for (size_t n : {16, 64, 256, 4096})
            rows.push_back({"Cold", w, n});
        rows.push_back({"Batch", w, 4096});
    }
    for (string mode : {"Cold", "Batch", "Churn"})
        rows.push_back({mode, "ShuffledUniform", 4096});
    rows.push_back({"Churn", "Random", 256});
    return rows;
}
} // namespace lab
