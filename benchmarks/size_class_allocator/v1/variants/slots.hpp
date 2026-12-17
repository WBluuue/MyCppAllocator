#pragma once
#include "size_class_allocator/common/pools.hpp"
namespace lab
{
// Exactly one outstanding hole during the lookup experiment. No timed heap calls.
class Slots final : public Resource
{
    std::vector<std::byte> storage;
    std::byte *base;
    size_t next = 0;
    void *hole = nullptr;

  public:
    explicit Slots(size_t n) : storage(4096 * n + 15)
    {
        void *p = storage.data();
        auto space = storage.size();
        base = static_cast<std::byte *>(std::align(16, n * 4096, p, space));
        check(base, "slot alignment");
    }
    void *do_allocate(size_t b, size_t a) override
    {
        if (b != 4096 || a != 16)
            throw std::bad_alloc{};
        if (hole)
            return std::exchange(hole, nullptr);
        if (next >= storage.size() / 4096)
            throw std::bad_alloc{};
        return base + 4096 * next++;
    }
    void do_deallocate(void *p, size_t, size_t) noexcept override { hole = p; }
    bool do_is_equal(const Resource &r) const noexcept override { return this == &r; }
};
} // namespace lab
