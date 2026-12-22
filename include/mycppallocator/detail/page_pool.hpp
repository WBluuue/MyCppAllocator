#pragma once

#include<mycppallocator/detail/pool_page.hpp>

#include<cstddef>
#include<memory_resource>

namespace mycppallocator::detail
{

class PagePool
{
private:
    struct PageList
    {
        PoolPage* head{nullptr};
        PoolPage* tail{nullptr};
    };

    std::pmr::memory_resource* const upstream_;
    const std::size_t block_size_;

    PageList available_;
    PageList full_;

    PoolPage* empty_{nullptr};

    static void push_back(PageList& list,PoolPage* page) noexcept
    {
        page->prev_=list.tail;
        page->next_=nullptr;
        if(list.tail!=nullptr)
        {
            list.tail->next_=page;
        }
        else
        {
            list.head=page;
        }
        list.tail=page;
    }

    static void unlink(PageList& list,PoolPage* page) noexcept
    {
        if(page->prev_!=nullptr)
        {
            page->prev_->next_=page->next_;
        }
        else
        {
            list.head=page->next_;
        }
        if(page->next_!=nullptr)
        {
            page->next_->prev_=page->prev_;
        }
        else
        {
            list.tail=page->prev_;
        }
        page->prev_=nullptr;
        page->next_=nullptr;
    }

public:
    explicit PagePool(  std::size_t block_size,
                        std::pmr::memory_resource& upstream) noexcept
        :upstream_(&upstream),
         block_size_(block_size)
    {}

    ~PagePool()
    {
        release();
    }

    PagePool(const PagePool&)=delete;
    PagePool& operator=(const PagePool&)=delete;
    PagePool(PagePool&&)=delete;
    PagePool& operator=(PagePool&&)=delete;

    void* allocate()
    {
        if(available_.head==nullptr)
        {
            if(empty_==nullptr)
            {
                auto* page=PoolPage::create(block_size_,*upstream_);
                push_back(available_,page);
            }
            else
            {
                push_back(available_,empty_);
                empty_=nullptr;
            }
        }

        auto* page=available_.head;
        void* block=page->allocate();
        if(page->full())
        {
            unlink(available_,page);
            push_back(full_,page);
        }
        return block;
    }

    void deallocate(void* ptr) noexcept
    {
        auto* page=PoolPage::from_block(ptr,block_size_);

        const bool was_full=page->full();

        page->deallocate(ptr);

        if(page->empty())
        {
            unlink(available_,page);
                
            if(empty_==nullptr)
            {
                empty_=page;
            }
            else
            {
                PoolPage::destroy(page,*upstream_);
            }
        }
        else if(was_full)
        {
            unlink(full_,page);
            push_back(available_,page);
        }
    }

    void release() noexcept
    {
        auto clear=[this](PageList& list) noexcept
        {
            while(list.head!=nullptr)
            {
                auto* page=list.head;
                unlink(list,page);
                PoolPage::destroy(page,*upstream_);
            }
        };
        clear(available_);
        clear(full_);
        if(empty_!=nullptr)
        {
            PoolPage::destroy(empty_,*upstream_);
            empty_=nullptr;
        }
    }
};

}
