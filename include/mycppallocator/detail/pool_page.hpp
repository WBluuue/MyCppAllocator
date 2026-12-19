#pragma once

#include<cstddef>
#include<cstdint>
#include<memory>
#include<memory_resource>
#include<new>

namespace mycppallocator::detail
{

class PoolPage
{
private:
    struct FreeNode
    {
        FreeNode* next;
    };

    FreeNode* free_head_{nullptr};
    std::byte* cursor_;
    std::byte* end_;

    std::size_t block_size_;
    std::size_t page_size_;
    std::size_t used_{0};

    PoolPage* prev_{nullptr};
    PoolPage* next_{nullptr};

    friend class PagePool;

    PoolPage(   std::byte* first,
                std::size_t block_size,
                std::size_t page_size) noexcept
        :cursor_(first),
         end_(first+(page_size-header_size())/block_size*block_size),
         block_size_(block_size),
         page_size_(page_size)
    {}

    ~PoolPage()=default;

public:
    PoolPage(const PoolPage&)=delete;
    PoolPage& operator=(const PoolPage&)=delete;
    PoolPage(PoolPage&&)=delete;
    PoolPage& operator=(PoolPage&&)=delete;

    static constexpr std::size_t page_size_for(std::size_t block_size) noexcept
    {
        return block_size<=256?4096:8192;
    }

    static constexpr std::size_t header_size() noexcept
    {
        return (sizeof(PoolPage)+63)&~std::size_t{63};
    }

    static PoolPage* create(std::size_t block_size,std::pmr::memory_resource& upstream)
    {
        const auto page_size=page_size_for(block_size);
        void* storage=upstream.allocate(page_size,page_size);
        
        auto* bytes=static_cast<std::byte*>(storage);
        return ::new(storage)PoolPage(bytes+header_size(),block_size,page_size);
    }

    static void destroy(PoolPage* page,std::pmr::memory_resource& upstream) noexcept
    {
        void* storage=page;
        const auto page_size=page->page_size_;
        page->~PoolPage();
        upstream.deallocate(storage,page_size,page_size);
    }

    static PoolPage* from_block(void* ptr,std::size_t block_size) noexcept
    {
        const auto mask=static_cast<std::uintptr_t>(page_size_for(block_size)-1);
        return reinterpret_cast<PoolPage*>(reinterpret_cast<std::uintptr_t>(ptr)&~mask);
    }

    void* allocate() noexcept
    {
        if(free_head_!=nullptr)
        {
            auto* node=free_head_;
            free_head_=node->next;
            void* block=node;
            std::destroy_at(node);
            used_++;
            return block;
        }

        if(cursor_==end_)
        {
            return nullptr;
        }

        void* block=cursor_;
        cursor_+=block_size_;
        used_++;
        return block;
    }

    void deallocate(void* ptr) noexcept
    {
        free_head_=std::construct_at(static_cast<FreeNode*>(ptr),FreeNode{free_head_});
        used_--;
    }

    bool empty() const noexcept { return used_==0; }

    bool full() const noexcept { return free_head_==nullptr && cursor_==end_; }
};

}
