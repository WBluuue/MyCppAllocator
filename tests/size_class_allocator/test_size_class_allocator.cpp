#include "tracking_resource.hpp"

#include <mycppallocator/detail/page_pool.hpp>
#include <mycppallocator/detail/pool_page.hpp>
#include <mycppallocator/detail/size_class.hpp>
#include <mycppallocator/fixed_block_pool.hpp>
#include <mycppallocator/size_class_allocator.hpp>
#include <mycppallocator/size_class_resource.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory_resource>
#include <new>
#include <optional>
#include <random>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{

using mycppallocator::SizeClassAllocator;
using mycppallocator::detail::PagePool;
using mycppallocator::detail::PoolPage;
using test_support::TrackingResource;
using test_support::check_released;

// Independent reference for the V2 grouped size class layout.
constexpr std::array<std::size_t,20> expected_classes
{
    8,16,24,32,
    40,48,56,64,
    80,96,112,128,
    160,192,224,256,
    320,384,448,512
};

constexpr std::size_t reference_index(std::size_t bytes,std::size_t alignment)
{
    if(bytes>512 || alignment>64)
    {
        return expected_classes.size();
    }
    for(std::size_t i=0;i<expected_classes.size();++i)
    {
        const auto size=expected_classes[i];
        if(size>=bytes && size%alignment==0)
        {
            return i;
        }
    }
    return expected_classes.size();
}

std::size_t class_alignment(std::size_t size)
{
    std::size_t alignment=64;
    while(size%alignment!=0)
    {
        alignment/=2;
    }
    return alignment;
}

// Independent page geometry, including padding after the inline header.
constexpr std::size_t header_bytes=(sizeof(PoolPage)+63)/64*64;

constexpr std::size_t page_bytes(std::size_t size)
{
    return size<=256?4096:8192;
}

constexpr std::size_t page_capacity(std::size_t size)
{
    return (page_bytes(size)-header_bytes)/size;
}

std::uintptr_t address(const void* ptr)
{
    return reinterpret_cast<std::uintptr_t>(ptr);
}

PoolPage* check_first_block(const TrackingResource& upstream,void* block,std::size_t size)
{
    const auto bytes=page_bytes(size);
    REQUIRE(block!=nullptr);
    REQUIRE(address(block)%bytes==header_bytes);
    auto* page=PoolPage::from_block(block,size);
    REQUIRE(address(page)==address(block)-header_bytes);
    REQUIRE(upstream.owns(page,bytes,bytes));
    return page;
}

static_assert(!std::is_copy_constructible_v<PoolPage> && !std::is_move_constructible_v<PoolPage>);
static_assert(!std::is_copy_assignable_v<PoolPage> && !std::is_move_assignable_v<PoolPage>);
static_assert(!std::is_default_constructible_v<PoolPage> && !std::is_destructible_v<PoolPage>);
static_assert(noexcept(std::declval<PoolPage&>().allocate()));
static_assert(noexcept(std::declval<PoolPage&>().deallocate(nullptr)));
static_assert(noexcept(PoolPage::destroy(nullptr,std::declval<TrackingResource&>())));

TEST_CASE("PoolPage bounds every block and resolves its owner across two pages","[pool_page][layout]")
{
    REQUIRE(PoolPage::header_size()==header_bytes);
    REQUIRE(PoolPage::page_size_for(257)==8192);
    for(auto size:expected_classes)
    {
        const auto bytes=page_bytes(size);
        const auto n=page_capacity(size);
        CAPTURE(size,bytes,n);
        REQUIRE(PoolPage::page_size_for(size)==bytes);
        TrackingResource upstream;
        auto* a=PoolPage::create(size,upstream);
        auto* b=PoolPage::create(size,upstream);
        REQUIRE(a!=b);
        for(auto* page:{a,b})
        {
            REQUIRE(upstream.owns(page,bytes,bytes));
            REQUIRE(address(page)%bytes==0);
            REQUIRE(page->empty());
            REQUIRE_FALSE(page->full());
            const auto first=address(page)+header_bytes;
            for(std::size_t i=0;i<n;++i)
            {
                void* block=page->allocate();
                REQUIRE(address(block)==first+i*size);
                REQUIRE(address(block)%class_alignment(size)==0);
                REQUIRE(PoolPage::from_block(block,size)==page);
                REQUIRE_FALSE(page->empty());
                REQUIRE(page->full()==(i+1==n));
                std::fill_n(static_cast<std::byte*>(block),size,std::byte{0xa5});
            }
            const auto end=first+n*size;
            REQUIRE(end<=address(page)+bytes);
            REQUIRE(address(page)+bytes-end<size);
        }
        REQUIRE(upstream.allocate_calls==2);
        PoolPage::destroy(a,upstream);
        REQUIRE(upstream.outstanding_bytes==bytes);
        REQUIRE(upstream.owns(b,bytes,bytes));
        PoolPage::destroy(b,upstream);
        check_released(upstream,2);
    }
}

TEST_CASE("PoolPage returns null without advancing past the last complete block","[pool_page][exhaustion]")
{
    for(auto size:expected_classes)
    {
        CAPTURE(size);
        TrackingResource upstream;
        auto* page=PoolPage::create(size,upstream);
        for(std::size_t i=0;i<page_capacity(size);++i)
        {
            REQUIRE(page->allocate()!=nullptr);
        }
        REQUIRE(page->full());
        CHECK(page->allocate()==nullptr);
        CHECK(page->full());
        PoolPage::destroy(page,upstream);
        check_released(upstream,1);
    }
}

TEST_CASE("PoolPage reuses free blocks before bumping and survives a failed sibling allocation",
          "[pool_page][reuse]")
{
    for(auto size:expected_classes)
    {
        CAPTURE(size);
        TrackingResource upstream;
        auto* page=PoolPage::create(size,upstream);
        void* a=page->allocate();
        void* b=page->allocate();
        REQUIRE(a!=nullptr);
        REQUIRE(b!=nullptr);
        REQUIRE(a!=b);
        auto* live=static_cast<std::byte*>(page->allocate());
        REQUIRE(live!=nullptr);
        live[size-1]=std::byte{0x42};
        page->deallocate(a);
        page->deallocate(b);

        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(PoolPage::create(size,upstream),std::bad_alloc);
        REQUIRE(upstream.outstanding_bytes==page_bytes(size));
        REQUIRE(upstream.deallocate_calls==0);
        REQUIRE(page->allocate()==b);
        REQUIRE(page->allocate()==a);
        void* next=page->allocate();
        REQUIRE(address(next)==address(live)+size);
        REQUIRE(live[size-1]==std::byte{0x42});
        page->deallocate(next);
        page->deallocate(live);
        page->deallocate(a);
        REQUIRE_FALSE(page->empty());
        page->deallocate(b);
        REQUIRE(page->empty());
        REQUIRE_FALSE(page->full());
        for(int cycle=0;cycle<32;++cycle)
        {
            REQUIRE(page->allocate()==b);
            REQUIRE_FALSE(page->empty());
            page->deallocate(b);
            REQUIRE(page->empty());
        }
        REQUIRE(upstream.allocate_calls==2);
        PoolPage::destroy(page,upstream);
        check_released(upstream,1);
    }
}

static_assert(std::is_nothrow_constructible_v<PagePool,std::size_t,std::pmr::memory_resource&>);
static_assert(std::is_nothrow_destructible_v<PagePool>);
static_assert(!std::is_copy_constructible_v<PagePool> && !std::is_move_constructible_v<PagePool>);
static_assert(!std::is_copy_assignable_v<PagePool> && !std::is_move_assignable_v<PagePool>);
static_assert(noexcept(std::declval<PagePool&>().deallocate(nullptr)));
static_assert(noexcept(std::declval<PagePool&>().release()));

TEST_CASE("PagePool finishes the current page before reusing a reopened page","[page_pool][reuse]")
{
    for(auto size:expected_classes)
    {
        const auto n=page_capacity(size);
        CAPTURE(size,n);
        TrackingResource upstream;
        {
            PagePool pool(size,upstream);
            REQUIRE(upstream.allocate_calls==0);
            std::vector<void*> blocks(n);
            for(auto& block:blocks)
            {
                block=pool.allocate();
            }
            auto* a=check_first_block(upstream,blocks.front(),size);
            REQUIRE(a->full());
            REQUIRE(upstream.allocate_calls==1);
            void* first=pool.allocate();
            auto* b=check_first_block(upstream,first,size);
            REQUIRE(b!=a);
            REQUIRE_FALSE(b->full());
            pool.deallocate(blocks.front());
            REQUIRE_FALSE(a->full());

            for(std::size_t i=1;i<n;++i)
            {
                REQUIRE(address(pool.allocate())==address(first)+i*size);
            }
            REQUIRE(b->full());
            REQUIRE(pool.allocate()==blocks.front());
            REQUIRE(a->full());

            for(auto* block:blocks)
            {
                pool.deallocate(block);
            }
            REQUIRE(a->empty());
            REQUIRE(upstream.owns(a,page_bytes(size),page_bytes(size)));
            for(auto it=blocks.rbegin();it!=blocks.rend();++it)
            {
                REQUIRE(pool.allocate()==*it);
            }
            REQUIRE(a->full());
            REQUIRE(upstream.allocate_calls==2);
            REQUIRE(upstream.deallocate_calls==0);
        }
        check_released(upstream,2);
    }
}

TEST_CASE("PagePool preserves list order across growth failures and releases both lists",
          "[page_pool][release]")
{
    constexpr std::size_t size=512;
    constexpr auto n=page_capacity(size);
    TrackingResource upstream;
    {
        PagePool pool(size,upstream);
        pool.release();
        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(pool.allocate(),std::bad_alloc);
        check_released(upstream,0);

        std::array<std::array<std::byte*,n>,4> blocks{};
        std::array<PoolPage*,4> pages{};
        for(std::size_t id=0;id<blocks.size();++id)
        {
            for(auto& block:blocks[id])
            {
                block=static_cast<std::byte*>(pool.allocate());
                REQUIRE(block!=nullptr);
                block[size-1]=static_cast<std::byte>(id+1);
            }
            pages[id]=check_first_block(upstream,blocks[id][0],size);
            REQUIRE(pages[id]->full());
        }
        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(pool.allocate(),std::bad_alloc);
        REQUIRE(upstream.allocate_calls==6);
        REQUIRE(upstream.outstanding_bytes==4*page_bytes(size));
        for(std::size_t id=0;id<blocks.size();++id)
        {
            REQUIRE(pages[id]->full());
            for(auto* block:blocks[id])
            {
                REQUIRE(block[size-1]==static_cast<std::byte>(id+1));
            }
        }

        // Remove a middle node, the tail, the head and finally the sole full page.
        constexpr std::array<std::size_t,4> order{1,3,0,2};
        for(auto id:order)
        {
            pool.deallocate(blocks[id][0]);
            REQUIRE_FALSE(pages[id]->full());
        }
        // These pages are already available and must keep their queue positions.
        pool.deallocate(blocks[0][1]);
        pool.deallocate(blocks[3][1]);
        for(auto id:order)
        {
            if(id==0 || id==3)
            {
                REQUIRE(pool.allocate()==blocks[id][1]);
            }
            REQUIRE(pool.allocate()==blocks[id][0]);
            REQUIRE(pages[id]->full());
        }
        REQUIRE(upstream.allocate_calls==6);
        REQUIRE(upstream.deallocate_calls==0);

        // Retry growth and leave full, partial and empty pages for release.
        check_first_block(upstream,pool.allocate(),size);
        pool.deallocate(blocks[0][0]);
        for(auto* ptr:blocks[3])
        {
            pool.deallocate(ptr);
        }
        REQUIRE(upstream.owns(pages[3],page_bytes(size),page_bytes(size)));
        REQUIRE(pages[3]->empty());
        REQUIRE(upstream.outstanding_allocations==5);
        REQUIRE(upstream.deallocate_calls==0);
        pool.release();
        check_released(upstream,5);
        pool.release();
        check_released(upstream,5);

        // Populate both lists and the retained empty page before destruction.
        std::array<void*,n> returned{};
        for(auto& block:returned)
        {
            block=pool.allocate();
            REQUIRE(block!=nullptr);
        }
        for(std::size_t i=0;i<n+1;++i)
        {
            REQUIRE(pool.allocate()!=nullptr);
        }
        for(auto* block:returned)
        {
            pool.deallocate(block);
        }
        REQUIRE(upstream.outstanding_allocations==3);
        REQUIRE(upstream.deallocate_calls==5);
    }
    check_released(upstream,8);
}

TEST_CASE("PagePool retains one empty page through repeated reuse",
          "[page_pool][reclamation]")
{
    constexpr std::size_t size=64;
    constexpr auto n=page_capacity(size);
    TrackingResource upstream;
    {
        PagePool pool(size,upstream);
        void* block=pool.allocate();
        auto* page=check_first_block(upstream,block,size);
        for(int cycle=0;cycle<32;++cycle)
        {
            pool.deallocate(block);
            REQUIRE(upstream.outstanding_allocations==1);
            REQUIRE(upstream.outstanding_bytes==page_bytes(size));
            REQUIRE(upstream.deallocate_calls==0);
            REQUIRE(upstream.owns(page,page_bytes(size),page_bytes(size)));
            REQUIRE(page->empty());
            REQUIRE_FALSE(page->full());
            block=pool.allocate();
            REQUIRE(PoolPage::from_block(block,size)==page);
            REQUIRE_FALSE(page->empty());
            REQUIRE(upstream.allocate_calls==1);
        }

        std::array<void*,n> blocks{};
        blocks[0]=block;
        for(std::size_t i=1;i<n;++i)
        {
            blocks[i]=pool.allocate();
            REQUIRE(PoolPage::from_block(blocks[i],size)==page);
        }
        REQUIRE(page->full());
        REQUIRE(upstream.allocate_calls==1);
        pool.deallocate(blocks[0]);
        REQUIRE_FALSE(page->full());
        REQUIRE_FALSE(page->empty());
        for(std::size_t i=1;i<n;++i)
        {
            pool.deallocate(blocks[i]);
        }
        REQUIRE(upstream.owns(page,page_bytes(size),page_bytes(size)));
        REQUIRE(page->empty());
        REQUIRE(upstream.deallocate_calls==0);
        REQUIRE(pool.allocate()==blocks.back());
        pool.release();
        check_released(upstream,1);
        pool.release();
        check_released(upstream,1);
        REQUIRE(pool.allocate()!=nullptr);
        REQUIRE(upstream.allocate_calls==2);
    }
    check_released(upstream,2);
}

TEST_CASE("PagePool removes empty head middle and tail pages and prioritizes partial pages",
          "[page_pool][reclamation]")
{
    constexpr std::size_t size=512;
    constexpr auto n=page_capacity(size);
    constexpr auto bytes=page_bytes(size);
    for(bool old_empty:{false,true})
    {
        for(std::size_t victim=0;victim<3;++victim)
        {
            CAPTURE(old_empty,victim);
            TrackingResource upstream;
            {
                PagePool pool(size,upstream);
                std::array<std::array<std::byte*,n>,4> blocks{};
                std::array<std::uintptr_t,4> bases{};
                const std::size_t initial_pages=old_empty?4:3;
                for(std::size_t id=0;id<initial_pages;++id)
                {
                    for(auto& block:blocks[id])
                    {
                        block=static_cast<std::byte*>(pool.allocate());
                        REQUIRE(block!=nullptr);
                        block[size-1]=static_cast<std::byte>(id+1);
                    }
                    auto* page=check_first_block(upstream,blocks[id][0],size);
                    REQUIRE(page->full());
                    bases[id]=address(page);
                }

                // Page 3 becomes the older retained page, independently of the partial queue.
                if(old_empty)
                {
                    for(auto* block:blocks[3])
                    {
                        pool.deallocate(block);
                    }
                    REQUIRE(upstream.deallocate_calls==0);
                    REQUIRE(upstream.owns(reinterpret_cast<void*>(bases[3]),bytes,bytes));
                }

                // Reopen three full pages in order, then empty the selected partial page.
                for(std::size_t id=0;id<3;++id)
                {
                    pool.deallocate(blocks[id][0]);
                }
                for(std::size_t i=1;i<n;++i)
                {
                    pool.deallocate(blocks[victim][i]);
                    REQUIRE(upstream.deallocate_calls==(old_empty && i+1==n?1u:0u));
                }
                REQUIRE(upstream.owns(reinterpret_cast<void*>(bases[victim]),bytes,bytes)==!old_empty);
                const auto retained=old_empty?std::size_t{3}:victim;
                REQUIRE(upstream.owns(reinterpret_cast<void*>(bases[retained]),bytes,bytes));
                REQUIRE(upstream.outstanding_allocations==3);
                REQUIRE(upstream.outstanding_bytes==3*bytes);

                // The surviving partial pages keep FIFO order and live payloads.
                for(std::size_t id=0;id<3;++id)
                {
                    if(id==victim)
                    {
                        continue;
                    }
                    REQUIRE(upstream.owns(reinterpret_cast<void*>(bases[id]),bytes,bytes));
                    for(std::size_t i=1;i<n;++i)
                    {
                        REQUIRE(blocks[id][i][size-1]==static_cast<std::byte>(id+1));
                    }
                    REQUIRE(pool.allocate()==blocks[id][0]);
                }
                // Only after exhausting partial pages may the retained page be reused.
                for(auto it=blocks[retained].rbegin();it!=blocks[retained].rend();++it)
                {
                    REQUIRE(pool.allocate()==*it);
                }
                REQUIRE(upstream.allocate_calls==initial_pages);
                REQUIRE(upstream.outstanding_allocations==3);

                // All pages are full. Growth must reach the upstream, with no stale empty owner.
                upstream.fail_next_allocation();
                REQUIRE_THROWS_AS(pool.allocate(),std::bad_alloc);
                REQUIRE(upstream.allocate_calls==initial_pages+1);
                REQUIRE(upstream.outstanding_allocations==3);
                REQUIRE(upstream.outstanding_bytes==3*bytes);
                REQUIRE(upstream.deallocate_calls==(old_empty?1u:0u));
                REQUIRE_FALSE(upstream.invalid_deallocation);
                check_first_block(upstream,pool.allocate(),size);
                REQUIRE(upstream.outstanding_allocations==4);
            }
            check_released(upstream,(old_empty?4u:3u)+1);
        }
    }
}

TEST_CASE("PagePool follows a FIFO of pages and a LIFO of slots under seeded churn","[page_pool][mixed]")
{
    constexpr unsigned seed=42;
    std::mt19937 random(seed);
    for(auto size:expected_classes)
    {
        const auto n=page_capacity(size);
        CAPTURE(seed,size,n);
        TrackingResource upstream;
        PagePool pool(size,upstream);
        struct Slot
        {
            std::size_t page;
            std::byte* block;
            std::byte tag;
        };
        std::vector<Slot> live;
        auto record=[&](std::size_t id,std::byte* block)
        {
            const auto tag=static_cast<std::byte>(1+live.size()%251);
            std::fill_n(block,size,tag);
            live.push_back({id,block,tag});
        };
        std::array<PoolPage*,8> pages{};
        std::array<std::vector<std::byte*>,8> returned;
        std::deque<std::size_t> available;
        std::optional<std::size_t> retained;
        std::size_t reclaimed=0;
        auto fill_page=[&](std::size_t id)
        {
            REQUIRE(pages[id]==nullptr);
            const auto calls=upstream.allocate_calls;
            for(std::size_t i=0;i<n;++i)
            {
                auto* block=static_cast<std::byte*>(pool.allocate());
                if(i==0)
                {
                    auto* page=check_first_block(upstream,block,size);
                    REQUIRE(upstream.allocate_calls==calls+1);
                    REQUIRE(std::find(pages.begin(),pages.end(),page)==pages.end());
                    pages[id]=page;
                }
                REQUIRE(address(block)==address(pages[id])+header_bytes+i*size);
                record(id,block);
            }
            REQUIRE(pages[id]->full());
        };
        for(std::size_t id=0;id<pages.size();++id)
        {
            fill_page(id);
        }

        auto put=[&]
        {
            const auto i=random()%live.size();
            const auto [id,block,tag]=live[i];
            REQUIRE(std::all_of(block,block+size,[tag](std::byte b){return b==tag;}));
            live[i]=live.back();
            live.pop_back();
            if(returned[id].empty())
            {
                available.push_back(id);
            }
            returned[id].push_back(block);
            const bool became_empty=returned[id].size()==n;
            const auto base=address(pages[id]);
            if(became_empty)
            {
                const auto position=std::find(available.begin(),available.end(),id);
                REQUIRE(position!=available.end());
                available.erase(position);
            }
            const bool reclaim=became_empty && retained.has_value();
            pool.deallocate(block);
            if(reclaim)
            {
                ++reclaimed;
                pages[id]=nullptr;
                returned[id].clear();
                REQUIRE_FALSE(upstream.owns(reinterpret_cast<void*>(base),page_bytes(size),page_bytes(size)));
            }
            else
            {
                REQUIRE(upstream.owns(pages[id],page_bytes(size),page_bytes(size)));
                REQUIRE_FALSE(pages[id]->full());
                REQUIRE(pages[id]->empty()==became_empty);
                if(became_empty)
                {
                    retained=id;
                }
            }
            REQUIRE(upstream.deallocate_calls==reclaimed);
            REQUIRE(upstream.outstanding_allocations==pages.size()-reclaimed);
            REQUIRE_FALSE(upstream.invalid_deallocation);
        };
        auto take=[&]
        {
            if(available.empty())
            {
                REQUIRE(retained.has_value());
                available.push_back(*retained);
                retained.reset();
            }
            const auto id=available.front();
            auto* block=returned[id].back();
            returned[id].pop_back();
            if(returned[id].empty())
            {
                available.pop_front();
            }
            auto* reused=static_cast<std::byte*>(pool.allocate());
            REQUIRE(reused==block);
            REQUIRE(pages[id]->full()==returned[id].empty());
            REQUIRE_FALSE(pages[id]->empty());
            record(id,reused);
        };
        for(int step=0;step<2048;++step)
        {
            if((available.empty() && !retained) || (!live.empty() && random()%2))
            {
                put();
            }
            else
            {
                take();
            }
        }
        while(!live.empty())
        {
            put();
        }
        REQUIRE(available.empty());
        REQUIRE(retained.has_value());
        REQUIRE(reclaimed==pages.size()-1);
        REQUIRE(upstream.outstanding_allocations==1);
        REQUIRE(upstream.outstanding_bytes==page_bytes(size));
        while(!available.empty() || retained)
        {
            take();
        }
        REQUIRE(live.size()==n);
        REQUIRE(upstream.allocate_calls==pages.size());

        // Fill the reclaimed capacity again. Only the retained page was reused.
        for(std::size_t id=0;id<pages.size();++id)
        {
            if(pages[id]==nullptr)
            {
                fill_page(id);
            }
        }
        REQUIRE(live.size()==pages.size()*n);
        REQUIRE(upstream.allocate_calls==2*pages.size()-1);
        REQUIRE(upstream.deallocate_calls==pages.size()-1);
        pool.release();
        check_released(upstream,2*pages.size()-1);
    }
}

TEST_CASE("SizeClassAllocator routes every pooled size and alignment","[size_class_allocator][pooled]")
{
    for(std::size_t alignment=1;alignment<=64;alignment*=2)
    {
        for(std::size_t bytes=0;bytes<=512;++bytes)
        {
            const auto expected=reference_index(bytes,alignment);
            CAPTURE(bytes,alignment,expected);
            REQUIRE(expected<expected_classes.size());
            const auto size=expected_classes[expected];
            CAPTURE(size);
            TrackingResource upstream;
            {
                SizeClassAllocator allocator(upstream);
                auto* p=static_cast<std::byte*>(allocator.allocate(bytes,alignment));
                REQUIRE(p!=nullptr);
                REQUIRE(reinterpret_cast<std::uintptr_t>(p)%alignment==0);
                REQUIRE(reinterpret_cast<std::uintptr_t>(p)%class_alignment(size)==0);
                check_first_block(upstream,p,size);
                std::fill_n(p,std::max(bytes,std::size_t{1}),std::byte{0x5a});
                allocator.deallocate(p,bytes,alignment);

                // A canonical request must consume the block just returned.
                void* reused=allocator.allocate(size,1);
                REQUIRE(reused==p);
                allocator.deallocate(reused,size,1);
                REQUIRE(upstream.allocate_calls==1);
            }
            check_released(upstream,1);
        }
    }
}

TEST_CASE("SizeClassAllocator grows at each class capacity and preserves live blocks","[size_class_allocator][pooled]")
{
    for(auto size:expected_classes)
    {
        const auto alignment=class_alignment(size);
        const auto n=page_capacity(size);
        CAPTURE(size,alignment,n);
        TrackingResource upstream;
        {
            SizeClassAllocator allocator(upstream);
            std::vector<std::byte*> blocks(n+1);
            for(std::size_t i=0;i<=n;++i)
            {
                auto* p=static_cast<std::byte*>(allocator.allocate(size,1));
                REQUIRE(p!=nullptr);
                REQUIRE(reinterpret_cast<std::uintptr_t>(p)%alignment==0);
                blocks[i]=p;
                if(i==0 || i==n)
                {
                    check_first_block(upstream,p,size);
                }
                else
                {
                    REQUIRE(address(p)==address(blocks[0])+i*size);
                }
                REQUIRE(upstream.allocate_calls==(i<n?1u:2u));
                std::fill_n(p,size,static_cast<std::byte>(i%251));
            }
            REQUIRE(upstream.outstanding_bytes==2*page_bytes(size));
            auto* retained=PoolPage::from_block(blocks[0],size);
            const auto reclaimed=address(PoolPage::from_block(blocks[n],size));
            for(std::size_t i=0;i<=n;++i)
            {
                const auto value=static_cast<std::byte>(i%251);
                REQUIRE(std::all_of(blocks[i],blocks[i]+size,
                                    [value](std::byte b){return b==value;}));
                allocator.deallocate(blocks[i],size,1);
            }

            REQUIRE(upstream.owns(retained,page_bytes(size),page_bytes(size)));
            REQUIRE_FALSE(upstream.owns(reinterpret_cast<void*>(reclaimed),page_bytes(size),page_bytes(size)));
            REQUIRE(upstream.outstanding_allocations==1);
            REQUIRE(upstream.outstanding_bytes==page_bytes(size));
            REQUIRE(upstream.deallocate_calls==1);

            void* reused=allocator.allocate(size,alignment);
            REQUIRE(reused==blocks[n-1]);
            allocator.deallocate(reused,size,alignment);
            REQUIRE(upstream.allocate_calls==2);
            CHECK(upstream.deallocate_calls==1);
        }
        check_released(upstream,2);
    }
}

TEST_CASE("SizeClassAllocator retains at most one page per class after draining every class",
          "[size_class_allocator][reclamation]")
{
    class Upstream final:public std::pmr::memory_resource
    {
    public:
        TrackingResource first,second;

        bool owns(const void* ptr,std::size_t bytes,std::size_t alignment) const noexcept
        {
            return first.owns(ptr,bytes,alignment) || second.owns(ptr,bytes,alignment);
        }

    private:
        void* do_allocate(std::size_t bytes,std::size_t alignment) override
        {
            auto& resource=first.outstanding_allocations<=second.outstanding_allocations?first:second;
            return resource.allocate(bytes,alignment);
        }

        void do_deallocate(void* ptr,std::size_t bytes,std::size_t alignment) noexcept override
        {
            auto& resource=first.owns(ptr,bytes,alignment)?first:second;
            resource.deallocate(ptr,bytes,alignment);
        }

        bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
        {
            return this==&other;
        }
    };

    // Combine two existing 16-slot tracking resources for the 20 retained pages.
    Upstream upstream;
    {
        SizeClassAllocator allocator(upstream);
        std::array<PoolPage*,expected_classes.size()> retained{};
        std::array<void*,expected_classes.size()> last_returned{};
        std::size_t expected_bytes=0;

        for(std::size_t id=0;id<expected_classes.size();++id)
        {
            const auto size=expected_classes[id];
            const auto n=page_capacity(size);
            const auto bytes=page_bytes(size);
            CAPTURE(id,size,n);
            std::vector<void*> blocks(n+1);
            for(auto& block:blocks)
            {
                block=allocator.allocate(size,class_alignment(size));
                REQUIRE(block!=nullptr);
            }
            retained[id]=PoolPage::from_block(blocks[0],size);
            const auto extra=address(PoolPage::from_block(blocks[n],size));
            REQUIRE(upstream.owns(retained[id],bytes,bytes));
            REQUIRE(upstream.owns(reinterpret_cast<void*>(extra),bytes,bytes));
            REQUIRE(address(retained[id])!=extra);
            last_returned[id]=blocks[n-1];
            for(auto* block:blocks)
            {
                allocator.deallocate(block,size,class_alignment(size));
            }
            expected_bytes+=bytes;
            REQUIRE(upstream.owns(retained[id],bytes,bytes));
            REQUIRE_FALSE(upstream.owns(reinterpret_cast<void*>(extra),bytes,bytes));
            REQUIRE(upstream.first.outstanding_bytes+upstream.second.outstanding_bytes==expected_bytes);
            REQUIRE(upstream.first.outstanding_allocations+upstream.second.outstanding_allocations==id+1);
            REQUIRE(upstream.first.deallocate_calls+upstream.second.deallocate_calls==id+1);
        }

        constexpr std::size_t bound=96*1024;
        REQUIRE(expected_bytes==bound);
        REQUIRE(upstream.first.outstanding_bytes+upstream.second.outstanding_bytes==bound);
        REQUIRE(upstream.first.successful_allocations+upstream.second.successful_allocations==40);
        REQUIRE(upstream.first.deallocate_calls+upstream.second.deallocate_calls==20);

        for(std::size_t id=0;id<expected_classes.size();++id)
        {
            const auto size=expected_classes[id];
            const auto bytes=page_bytes(size);
            CAPTURE(id,size);
            REQUIRE(upstream.owns(retained[id],bytes,bytes));
            void* block=allocator.allocate(size,class_alignment(size));
            REQUIRE(block==last_returned[id]);
            allocator.deallocate(block,size,class_alignment(size));
        }
        REQUIRE(upstream.first.allocate_calls+upstream.second.allocate_calls==40);
        REQUIRE(upstream.first.outstanding_bytes+upstream.second.outstanding_bytes==bound);
        allocator.release();
        check_released(upstream.first,upstream.first.successful_allocations);
        check_released(upstream.second,upstream.second.successful_allocations);
        allocator.release();
        check_released(upstream.first,upstream.first.successful_allocations);
        check_released(upstream.second,upstream.second.successful_allocations);
    }
    check_released(upstream.first,upstream.first.successful_allocations);
    check_released(upstream.second,upstream.second.successful_allocations);
}

TEST_CASE("SizeClassAllocator keeps LIFO reuse local to each class","[size_class_allocator][pooled]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        void* a=allocator.allocate(17,8);
        void* b=allocator.allocate(24,1);
        REQUIRE(a!=b);
        allocator.deallocate(a,17,8);
        allocator.deallocate(b,24,1);

        void* other=allocator.allocate(17,16);
        REQUIRE(other!=a);
        REQUIRE(other!=b);
        check_first_block(upstream,other,32);
        allocator.deallocate(other,17,16);

        void* first=allocator.allocate(19,4);
        void* second=allocator.allocate(23,8);
        REQUIRE(first==b);
        REQUIRE(second==a);
        void* third=allocator.allocate(32,1);
        REQUIRE(third==other);
        CHECK(upstream.allocate_calls==2);
        allocator.deallocate(first,19,4);
        allocator.deallocate(second,23,8);
        allocator.deallocate(third,32,1);
    }
    check_released(upstream,2);
}

TEST_CASE("SizeClassAllocator uses max_align_t by default and ignores null returns","[size_class_allocator][pooled]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        allocator.deallocate(nullptr,0);
        allocator.deallocate(nullptr,SIZE_MAX,128);
        REQUIRE(upstream.allocate_calls==0);
        constexpr auto alignment=alignof(std::max_align_t);
        constexpr auto expected=reference_index(1,alignment);
        REQUIRE(expected<expected_classes.size());
        const auto size=expected_classes[expected];
        void* p=allocator.allocate(1);
        check_first_block(upstream,p,size);
        REQUIRE(reinterpret_cast<std::uintptr_t>(p)%alignment==0);
        allocator.deallocate(p,1);
        allocator.deallocate(nullptr,1);
        void* reused=allocator.allocate(1,alignment);
        REQUIRE(reused==p);
        allocator.deallocate(reused,1,alignment);
        CHECK(upstream.allocate_calls==1);
    }
    check_released(upstream,1);
}

TEST_CASE("SizeClassAllocator recovers from first and fifth page failures","[size_class_allocator][pooled]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(allocator.allocate(512,64),std::bad_alloc);
        REQUIRE(upstream.allocate_calls==1);
        REQUIRE(upstream.outstanding_bytes==0);

        std::array<std::byte*,4*page_capacity(512)> live{};
        for(std::size_t i=0;i<live.size();++i)
        {
            live[i]=static_cast<std::byte*>(allocator.allocate(512,64));
            REQUIRE(live[i]!=nullptr);
            live[i][511]=static_cast<std::byte>(i);
        }
        REQUIRE(upstream.outstanding_allocations==4);
        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(allocator.allocate(512,64),std::bad_alloc);
        REQUIRE(upstream.allocate_calls==6);
        REQUIRE(upstream.outstanding_bytes==4*page_bytes(512));
        REQUIRE(upstream.deallocate_calls==0);

        void* next=allocator.allocate(512,64);
        check_first_block(upstream,next,512);
        REQUIRE(upstream.allocate_calls==7);
        for(std::size_t i=0;i<live.size();++i)
        {
            REQUIRE(live[i][511]==static_cast<std::byte>(i));
            allocator.deallocate(live[i],512,64);
        }
        allocator.deallocate(next,512,64);
        REQUIRE(upstream.outstanding_allocations==1);
        REQUIRE(upstream.outstanding_bytes==page_bytes(512));
        REQUIRE(upstream.deallocate_calls==4);
    }
    check_released(upstream,5);
}

TEST_CASE("SizeClassAllocator reclaims pooled pages while preserving unpooled storage across failures",
          "[size_class_allocator][reclamation][mixed]")
{
    constexpr std::size_t size=512;
    constexpr auto n=page_capacity(size);
    constexpr auto bytes=page_bytes(size);
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        auto* large=static_cast<std::byte*>(allocator.allocate(513,8));
        auto* aligned=static_cast<std::byte*>(allocator.allocate(32,128));
        std::fill_n(large,513,std::byte{0x5a});
        std::fill_n(aligned,32,std::byte{0xa5});

        std::array<void*,n> blocks{};
        for(auto& block:blocks)
        {
            block=allocator.allocate(size,64);
            REQUIRE(block!=nullptr);
        }
        auto* retained=check_first_block(upstream,blocks[0],size);
        void* extra=allocator.allocate(size,64);
        const auto reclaimed=address(check_first_block(upstream,extra,size));
        for(auto* block:blocks)
        {
            allocator.deallocate(block,size,64);
        }
        allocator.deallocate(extra,size,64);
        REQUIRE(upstream.owns(retained,bytes,bytes));
        REQUIRE_FALSE(upstream.owns(reinterpret_cast<void*>(reclaimed),bytes,bytes));
        REQUIRE(upstream.outstanding_bytes==bytes+513+32);
        REQUIRE(upstream.outstanding_allocations==3);
        REQUIRE(upstream.deallocate_calls==1);

        upstream.fail_next_allocation();
        for(auto it=blocks.rbegin();it!=blocks.rend();++it)
        {
            REQUIRE(allocator.allocate(size,64)==*it);
        }
        REQUIRE(upstream.allocate_calls==4);
        REQUIRE_THROWS_AS(allocator.allocate(size,64),std::bad_alloc);
        REQUIRE(upstream.outstanding_bytes==bytes+513+32);
        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(allocator.allocate(1024,64),std::bad_alloc);

        REQUIRE(upstream.owns(large,513,8));
        REQUIRE(upstream.owns(aligned,32,128));
        REQUIRE(std::all_of(large,large+513,[](std::byte b){return b==std::byte{0x5a};}));
        REQUIRE(std::all_of(aligned,aligned+32,[](std::byte b){return b==std::byte{0xa5};}));
        allocator.deallocate(large,513,8);
        allocator.deallocate(aligned,32,128);
        for(auto* block:blocks)
        {
            allocator.deallocate(block,size,64);
        }
        REQUIRE(upstream.outstanding_bytes==bytes);
        REQUIRE(upstream.outstanding_allocations==1);
        REQUIRE(upstream.deallocate_calls==3);
        REQUIRE_FALSE(upstream.invalid_deallocation);
        allocator.release();
        check_released(upstream,4);

        REQUIRE(allocator.allocate(size,64)!=nullptr);
        REQUIRE(allocator.allocate(1024,64)!=nullptr);
    }
    check_released(upstream,6);
}

namespace sc=mycppallocator::detail;

static_assert(sc::step==8 && sc::count==expected_classes.size() && sc::max_size==512 && sc::max_alignment==64);
static_assert(sc::index(0,1)==0 && sc::index(512,64)==19);
static_assert(sc::index(SIZE_MAX,8)==sc::count);
static_assert(sc::pool_alignment(19)==64 && sc::block_size(19)==512);

TEST_CASE("Size class lookup table maps every aligned size","[size_class][size_class_allocator][mapping]")
{
    REQUIRE(sc::index_table.size()==64);
    for(std::size_t i=0;i<64;++i)
    {
        const auto bytes=(i+1)*8;
        CAPTURE(i,bytes);
        REQUIRE(sc::index_table[i]==reference_index(bytes,1));
    }
}

TEST_CASE("Size class layouts preserve the fixed pool stride","[size_class][size_class_allocator][mapping]")
{
    for(std::size_t i=0;i<expected_classes.size();++i)
    {
        const auto size=sc::block_size(i);
        const auto alignment=sc::pool_alignment(i);
        CAPTURE(i,size,alignment);
        REQUIRE(size==expected_classes[i]);
        REQUIRE(sc::index(size,1)==i);
        REQUIRE(sc::index(size,alignment)==i);
        REQUIRE(std::has_single_bit(alignment));
        REQUIRE(alignment>=8);
        REQUIRE(alignment<=64);
        REQUIRE(size%alignment==0);
        REQUIRE((alignment==64 || size%(2*alignment)!=0));
        REQUIRE(alignment==class_alignment(expected_classes[i]));

        mycppallocator::FixedBlockPool pool(size,alignment,1);
        REQUIRE(pool.stride()==size);
        REQUIRE(pool.alignment()==alignment);
    }
}

TEST_CASE("Every pooled request selects the first compatible size class","[size_class][size_class_allocator][mapping]")
{
    for(std::size_t bytes=0;bytes<=512;++bytes)
    {
        CAPTURE(bytes);
        REQUIRE(sc::index(bytes)==reference_index(bytes,alignof(std::max_align_t)));
        for(std::size_t alignment=1;alignment<=64;alignment*=2)
        {
            const auto expected=reference_index(bytes,alignment);
            const auto i=sc::index(bytes,alignment);
            CAPTURE(alignment,i,expected);
            REQUIRE(expected<expected_classes.size());
            REQUIRE(i<sc::count);
            REQUIRE(i==expected);
            REQUIRE(sc::block_size(i)==expected_classes[expected]);
            REQUIRE(sc::pool_alignment(i)%alignment==0);
        }
    }
}

TEST_CASE("Oversized and over-aligned requests bypass size classes","[size_class][size_class_allocator][mapping]")
{
    for(int bit=0;bit<std::numeric_limits<std::size_t>::digits;++bit)
    {
        const auto alignment=std::size_t{1}<<bit;
        CAPTURE(alignment);
        for(auto bytes:{std::size_t{513},std::size_t{514},std::size_t{1024},SIZE_MAX-1,SIZE_MAX})
        {
            CAPTURE(bytes);
            REQUIRE(sc::index(bytes,alignment)==sc::count);
        }
        if(alignment>64)
        {
            for(std::size_t bytes=0;bytes<=512;++bytes)
            {
                CAPTURE(bytes);
                REQUIRE(sc::index(bytes,alignment)==sc::count);
            }
        }
    }
}

static_assert(!std::is_copy_constructible_v<SizeClassAllocator>);
static_assert(!std::is_copy_assignable_v<SizeClassAllocator>);
static_assert(!std::is_move_constructible_v<SizeClassAllocator>);
static_assert(!std::is_move_assignable_v<SizeClassAllocator>);
static_assert(std::is_nothrow_destructible_v<SizeClassAllocator>);

TEST_CASE("SizeClassAllocator supports default construction and destruction","[size_class_allocator][construction]")
{
    REQUIRE_NOTHROW(SizeClassAllocator{});
}

TEST_CASE("Unused SizeClassAllocator leaves its borrowed resource untouched","[size_class_allocator][construction]")
{
    test_support::TrackingResource upstream;
    upstream.fail_next_allocation();
    {
        SizeClassAllocator allocator(upstream);
        REQUIRE(upstream.allocate_calls==0);
    }
    CHECK(upstream.allocate_calls==0);
    test_support::check_released(upstream,0);
}

TEST_CASE("SizeClassAllocator forwards unpooled sizes and alignments exactly","[size_class_allocator][unpooled]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        struct Request
        {
            std::size_t bytes,alignment;
        };
        constexpr Request requests[]={{513,1},{512,128},{0,128},{7,256},{1025,64}};
        for(auto [bytes,alignment]:requests)
        {
            CAPTURE(bytes,alignment);
            const auto stored=std::max(bytes,std::size_t{1});
            auto* p=static_cast<std::byte*>(allocator.allocate(bytes,alignment));
            REQUIRE(p!=nullptr);
            REQUIRE(reinterpret_cast<std::uintptr_t>(p)%alignment==0);
            REQUIRE(upstream.owns(p,stored,alignment));
            REQUIRE(upstream.outstanding_bytes==stored);
            std::fill_n(p,stored,std::byte{0x5a});
            allocator.deallocate(nullptr,bytes,alignment);
            REQUIRE(upstream.owns(p,stored,alignment));
            allocator.deallocate(p,bytes,alignment);
            REQUIRE(upstream.outstanding_allocations==0);
            REQUIRE_FALSE(upstream.invalid_deallocation);
        }
    }
    check_released(upstream,5);
}

TEST_CASE("SizeClassAllocator preserves live blocks across vector growth and unordered removal",
          "[size_class_allocator][unpooled]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        std::array<std::byte*,12> live{};
        for(std::size_t i=0;i<live.size();++i)
        {
            live[i]=static_cast<std::byte*>(allocator.allocate(513+i,128));
            REQUIRE(upstream.owns(live[i],513+i,128));
            std::fill_n(live[i],513+i,static_cast<std::byte>(i+1));
        }
        // Remove the first, a middle and the current last entry, then the relocated owners.
        std::size_t remaining=live.size();
        for(auto index:{0,4,9,11,10,7,1,5,3,8,6,2})
        {
            CAPTURE(index);
            REQUIRE(upstream.outstanding_allocations==remaining);
            for(std::size_t i=0;i<live.size();++i)
            {
                if(!live[i])
                {
                    continue;
                }
                REQUIRE(upstream.owns(live[i],513+i,128));
                REQUIRE(std::all_of(live[i],live[i]+513+i,
                    [i](std::byte b){return b==static_cast<std::byte>(i+1);}));
            }
            allocator.deallocate(live[index],513+index,128);
            live[index]=nullptr;
            --remaining;
            REQUIRE(upstream.deallocate_calls==live.size()-remaining);
            REQUIRE_FALSE(upstream.invalid_deallocation);
        }
    }
    check_released(upstream,12);
}

TEST_CASE("SizeClassAllocator propagates upstream failure without losing unpooled records",
          "[size_class_allocator][unpooled]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        auto* first=static_cast<std::byte*>(allocator.allocate(513));
        REQUIRE(upstream.owns(first,513,alignof(std::max_align_t)));
        first[512]=std::byte{0x42};
        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(allocator.allocate(16,128),std::bad_alloc);
        // Fail before the backing allocator sees an impossible allocation size.
        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(allocator.allocate(SIZE_MAX),std::bad_alloc);
        upstream.fail_next_allocation();
        REQUIRE_THROWS_AS(allocator.allocate(SIZE_MAX-1,64),std::bad_alloc);
        REQUIRE(upstream.allocate_calls==4);
        REQUIRE(upstream.outstanding_bytes==513);
        REQUIRE(upstream.deallocate_calls==0);
        void* second=allocator.allocate(16,128);
        REQUIRE(upstream.owns(second,16,128));
        REQUIRE(upstream.owns(first,513,alignof(std::max_align_t)));
        REQUIRE(first[512]==std::byte{0x42});
        allocator.deallocate(first,513);
        allocator.deallocate(second,16,128);
    }
    check_released(upstream,2);
}

TEST_CASE("SizeClassAllocator releases mixed storage repeatedly and can be reused",
          "[size_class_allocator][release]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        static_assert(noexcept(allocator.release()));
        allocator.release();
        for(std::size_t cycle=1;cycle<=2;++cycle)
        {
            CAPTURE(cycle);
            void* returned=allocator.allocate(8,8);
            check_first_block(upstream,returned,8);
            allocator.deallocate(returned,8,8);
            for(std::size_t i=0;i<page_capacity(512)+1;++i)
            {
                REQUIRE(allocator.allocate(512,64)!=nullptr);
            }
            REQUIRE(allocator.allocate(900,32)!=nullptr);
            REQUIRE(allocator.allocate(0,128)!=nullptr);
            REQUIRE(upstream.outstanding_allocations==5);
            REQUIRE(upstream.outstanding_bytes==page_bytes(8)+2*page_bytes(512)+900+1);
            allocator.release();
            check_released(upstream,cycle*5);
            allocator.release();
            check_released(upstream,cycle*5);
        }
    }
    check_released(upstream,10);
}

TEST_CASE("SizeClassAllocator destruction reclaims outstanding mixed allocations",
          "[size_class_allocator][release]")
{
    TrackingResource upstream;
    {
        SizeClassAllocator allocator(upstream);
        REQUIRE(allocator.allocate(24,8)!=nullptr);
        REQUIRE(allocator.allocate(513)!=nullptr);
        REQUIRE(allocator.allocate(8,128)!=nullptr);
        REQUIRE(upstream.outstanding_allocations==3);
        REQUIRE(upstream.deallocate_calls==0);
    }
    check_released(upstream,3);
}

}

namespace
{

using mycppallocator::SizeClassResource;

static_assert(std::is_base_of_v<std::pmr::memory_resource,SizeClassResource>);
static_assert(!std::is_copy_constructible_v<SizeClassResource>);
static_assert(!std::is_copy_assignable_v<SizeClassResource>);
static_assert(!std::is_move_constructible_v<SizeClassResource>);
static_assert(!std::is_move_assignable_v<SizeClassResource>);

TEST_CASE("SizeClassResource forwards PMR requests and supports release and reuse",
          "[size_class_allocator][pmr]")
{
    TrackingResource upstream;
    {
        SizeClassResource resource(upstream);
        std::pmr::memory_resource* base=&resource;
        REQUIRE(upstream.allocate_calls==0);
        void* small=base->allocate(65,16);
        void* large=base->allocate(513,16);
        void* aligned=base->allocate(32,128);
        check_first_block(upstream,small,80);
        REQUIRE(reinterpret_cast<std::uintptr_t>(small)%16==0);
        REQUIRE(upstream.owns(large,513,16));
        REQUIRE(upstream.owns(aligned,32,128));
        REQUIRE(reinterpret_cast<std::uintptr_t>(aligned)%128==0);
        base->deallocate(large,513,16);
        base->deallocate(aligned,32,128);
        base->deallocate(small,65,16);
        REQUIRE(upstream.outstanding_allocations==1);
        REQUIRE(base->allocate(80,1)==small);
        REQUIRE(base->allocate(600)!=nullptr);
        resource.release();
        check_released(upstream,4);

        REQUIRE(base->allocate(65,16)!=nullptr);
        REQUIRE(base->allocate(600)!=nullptr);
        REQUIRE(upstream.outstanding_allocations==2);
    }
    check_released(upstream,6);
}

TEST_CASE("SizeClassResource equality depends on instance identity","[size_class_allocator][pmr]")
{
    TrackingResource upstream;
    SizeClassResource first(upstream),second(upstream),other;
    REQUIRE(first.is_equal(first));
    REQUIRE_FALSE(first.is_equal(second));
    REQUIRE_FALSE(second.is_equal(first));
    REQUIRE_FALSE(first.is_equal(other));
    REQUIRE_FALSE(first.is_equal(upstream));
    REQUIRE_FALSE(upstream.is_equal(first));
    std::pmr::memory_resource* base=&other;
    void* p=base->allocate(64);
    REQUIRE(p!=nullptr);
    base->deallocate(p,64);
}

TEST_CASE("PMR vector grows across the pooled limit and preserves its elements",
          "[size_class_allocator][pmr]")
{
    TrackingResource upstream;
    {
        SizeClassResource resource(upstream);
        std::pmr::vector<int> values(&resource);
        values.reserve(4);
        const auto initial=values.capacity();
        for(int i=0;i<1024;++i)
        {
            values.push_back(i);
        }
        REQUIRE(values.capacity()>initial);
        REQUIRE(values.get_allocator().resource()==&resource);
        REQUIRE(upstream.owns(values.data(),values.capacity()*sizeof(int),alignof(int)));
        for(int i=0;i<1024;++i)
        {
            REQUIRE(values[i]==i);
        }
    }
    check_released(upstream,upstream.successful_allocations);
}

TEST_CASE("PMR string grows beyond inline storage and returns its buffer",
          "[size_class_allocator][pmr]")
{
    TrackingResource upstream;
    SizeClassResource resource(upstream);
    {
        std::pmr::string text(&resource);
        text.assign(text.capacity()+1024,'a');
        const auto length=text.size();
        text.append(text.capacity()+1,'b');
        REQUIRE(text.get_allocator().resource()==&resource);
        REQUIRE(text.size()>length);
        REQUIRE(text[length-1]=='a');
        REQUIRE(text[length]=='b');
        REQUIRE(upstream.outstanding_bytes>=text.size()+1);
    }
    CHECK(upstream.outstanding_allocations==0);
    check_released(upstream,upstream.successful_allocations);
}

TEST_CASE("PMR unordered_map preserves nodes across rehash and cleans up mixed storage",
          "[size_class_allocator][pmr]")
{
    TrackingResource upstream;
    SizeClassResource resource(upstream);
    {
        std::pmr::unordered_map<int,int> map(&resource);
        for(int i=0;i<256;++i)
        {
            map.emplace(i,i*i);
        }
        const auto buckets=map.bucket_count();
        map.rehash(2*buckets);
        REQUIRE(map.bucket_count()>buckets);
        REQUIRE(map.get_allocator().resource()==&resource);
        REQUIRE(upstream.outstanding_allocations>0);
        for(int i=0;i<256;++i)
        {
            REQUIRE(map.at(i)==i*i);
        }
    }
    resource.release();
    check_released(upstream,upstream.successful_allocations);
}

TEST_CASE("PMR vector copy construction selects the default or explicit resource and assignment keeps its target",
          "[size_class_allocator][pmr]")
{
    struct DefaultResourceGuard
    {
        std::pmr::memory_resource* previous;
        ~DefaultResourceGuard()
        {
            std::pmr::set_default_resource(previous);
        }
    };

    auto* original=std::pmr::get_default_resource();
    SizeClassResource source_resource,default_resource,target_resource;
    {
        DefaultResourceGuard guard{std::pmr::set_default_resource(&default_resource)};
        const std::pmr::vector<int> source({1,2,3,4},&source_resource);
        std::pmr::vector<int> copy(source);
        REQUIRE(copy.get_allocator().resource()==&default_resource);
        REQUIRE(copy.data()!=source.data());
        REQUIRE(copy==source);

        std::pmr::vector<int> explicit_copy(source,&target_resource);
        REQUIRE(explicit_copy.get_allocator().resource()==&target_resource);
        REQUIRE(explicit_copy==source);
        std::pmr::vector<int> assigned(&target_resource);
        assigned=source;
        REQUIRE(assigned.get_allocator().resource()==&target_resource);
        REQUIRE(assigned==source);
    }
    CHECK(std::pmr::get_default_resource()==original);
}

TEST_CASE("PMR vector move construction and equal-resource assignment transfer storage",
          "[size_class_allocator][pmr]")
{
    SizeClassResource resource;
    std::pmr::vector<int> source({1,2,3},&resource);
    const auto* storage=source.data();
    std::pmr::vector<int> moved(std::move(source));
    REQUIRE(moved.get_allocator().resource()==&resource);
    REQUIRE(moved.data()==storage);
    std::pmr::vector<int> target({4,5},&resource);
    target=std::move(moved);
    REQUIRE(target.get_allocator().resource()==&resource);
    REQUIRE(target.data()==storage);
    REQUIRE(target.size()==3);
    CHECK(target[2]==3);
}

TEST_CASE("PMR vector move assignment across unequal resources uses target storage",
          "[size_class_allocator][pmr]")
{
    TrackingResource from,to;
    {
        SizeClassResource source_resource(from),target_resource(to);
        // Unpooled buffers expose exact ownership through the two upstreams.
        std::pmr::vector<int> source(256,42,&source_resource);
        std::pmr::vector<int> target(&target_resource);
        REQUIRE(from.owns(source.data(),source.capacity()*sizeof(int),alignof(int)));
        const auto original=reinterpret_cast<std::uintptr_t>(source.data());
        target=std::move(source);
        REQUIRE(target.get_allocator().resource()==&target_resource);
        REQUIRE(reinterpret_cast<std::uintptr_t>(target.data())!=original);
        REQUIRE(to.owns(target.data(),target.capacity()*sizeof(int),alignof(int)));
        REQUIRE(target.size()==256);
        CHECK(std::all_of(target.begin(),target.end(),[](int value){return value==42;}));
    }
    check_released(from,from.successful_allocations);
    check_released(to,to.successful_allocations);
}

}

TEST_CASE("SizeClassAllocator preserves live ranges during a seeded mixed trace",
          "[size_class_allocator][mixed]")
{
    struct Request
    {
        std::size_t bytes,alignment;
    };
    struct Allocation
    {
        Request request;
        std::byte* data;
        std::byte pattern;
    };

    // At most six retained pages plus ten live unpooled blocks fit TrackingResource.
    constexpr std::array requests{
        Request{0,1},Request{513,8},Request{17,8},Request{0,128},
        Request{8,2},Request{9,4},Request{24,1},Request{17,16},
        Request{32,32},Request{63,64},Request{512,64},Request{511,8},
        Request{1,256},Request{512,128},Request{1025,16},Request{777,64}
    };
    constexpr unsigned seed=0x51A7C0DEu;
    std::mt19937 random(seed);
    test_support::TrackingResource upstream;
    mycppallocator::SizeClassAllocator allocator(upstream);
    std::vector<Allocation> live;
    constexpr std::size_t limit=10;
    live.reserve(limit);

    for(std::size_t cycle=0;cycle<2;++cycle)
    {
        for(std::size_t step=0;step<1024;++step)
        {
            CAPTURE(seed,cycle,step);
            // Start each cycle with both routes and both forms of zero-size request.
            if(step<4 || live.empty() || (live.size()<limit && random()%2==0))
            {
                const auto request=requests[step<4?step:random()%requests.size()];
                CAPTURE(request.bytes,request.alignment);
                auto* data=static_cast<std::byte*>(allocator.allocate(request.bytes,request.alignment));
                REQUIRE(data!=nullptr);
                const auto address=reinterpret_cast<std::uintptr_t>(data);
                REQUIRE(address%request.alignment==0);
                // Compare address differences without adding sizes to integer addresses.
                for(const auto& other:live)
                {
                    const auto start=reinterpret_cast<std::uintptr_t>(other.data);
                    REQUIRE(address!=start);
                    if(address<start)
                    {
                        REQUIRE(start-address>=request.bytes);
                    }
                    else
                    {
                        REQUIRE(address-start>=other.request.bytes);
                    }
                }
                const auto pattern=static_cast<std::byte>(1+step%255);
                std::fill_n(data,request.bytes,pattern);
                live.push_back({request,data,pattern});
            }
            else
            {
                const auto i=random()%live.size();
                const auto block=live[i];
                live.erase(live.begin()+i);
                allocator.deallocate(block.data,block.request.bytes,block.request.alignment);
            }

            for(const auto& block:live)
            {
                REQUIRE(std::all_of(block.data,block.data+block.request.bytes,
                                    [&](std::byte b){return b==block.pattern;}));
            }
        }
        live.clear();
        allocator.release();
        test_support::check_released(upstream,upstream.successful_allocations);
    }
}
