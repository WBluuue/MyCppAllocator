#pragma once

#include<cstddef>
#include<limits>
#include<utility>
#include<memory>
#include<new>
#include<stdexcept>
#include<type_traits>

namespace mycppallocator
{

template<typename T,std::size_t N>
    requires (N>0 && N<=std::numeric_limits<std::size_t>::max()/sizeof(T))
class SmallVector
{
private:
    using InlineArray=T[N];

    struct HeapStorage
    {
        T* data;
        std::size_t size;
        std::size_t capacity;
    };

    alignas(T) std::byte buffer[sizeof(T)*N];
    T* data_{inline_data()};
    std::size_t size_{0};
    std::size_t capacity_{N};

    using Alloc=std::allocator<T>;
    using Trait=std::allocator_traits<Alloc>;
    static constexpr bool can_relocate_to_heap=
        std::is_copy_constructible_v<T> || std::is_nothrow_move_constructible_v<T>;
    static constexpr bool nothrow_inline_move=
        std::is_nothrow_move_constructible_v<T> || std::is_nothrow_copy_constructible_v<T>;

    [[no_unique_address]] Alloc alloc{};

    // Obtain the implicitly created array before any element lifetime begins.
    T* inline_data() noexcept
    {
        return *std::launder(reinterpret_cast<InlineArray*>(&buffer));
    }

    // Raw slot in this object's buffer, even while data_ points to the heap.
    T* inline_slot(std::size_t i) noexcept
    {
        return reinterpret_cast<T*>(buffer+i*sizeof(T));
    }

    // Requires a live element in the active array, including unpublished prefixes.
    T* element_ptr(std::size_t i) noexcept
    {
        T* ptr=data_+i;
        return is_inline()?std::launder(ptr):ptr;
    }

    const T* element_ptr(std::size_t i) const noexcept
    {
        const T* ptr=data_+i;
        return is_inline()?std::launder(ptr):ptr;
    }

    // Requires heap mode. The returned block now belongs to the caller.
    HeapStorage detach_heap() noexcept
    {
        const HeapStorage storage{data_,size_,capacity_};
        data_=inline_data();
        size_=0;
        capacity_=N;
        return storage;
    }

    // Install a prepared block after releasing the target's old storage.
    void adopt_heap(const HeapStorage& storage) noexcept
    {
        data_=storage.data;
        size_=storage.size;
        capacity_=storage.capacity;
    }

    // Destroy the active range and report whether the old heap was released.
    bool release_storage() noexcept
    {
        clear();
        if(is_inline())
        {
            return false;
        }
        Trait::deallocate(alloc,data_,capacity_);
        return true;
    }

    void reset_inline() noexcept
    {
        if(release_storage())
        {
            data_=inline_data();
            capacity_=N;
        }
    }

    // The incoming block is already independent of the old target.
    void replace_with_heap(const HeapStorage& storage) noexcept
    {
        release_storage();
        adopt_heap(storage);
    }

    // The target's inline slots are unused, even if it still owns a heap.
    std::size_t move_inline_elements(SmallVector& other) noexcept(nothrow_inline_move)
    {
        const std::size_t newSize=other.size_;
        for(std::size_t i=0;i<newSize;i++)
        {
            if constexpr(nothrow_inline_move)
            {
                std::construct_at(inline_slot(i),std::move_if_noexcept(*other.element_ptr(i)));
            }
            else
            {
                try
                {
                    std::construct_at(inline_slot(i),std::move_if_noexcept(*other.element_ptr(i)));
                }
                catch(...)
                {
                    for(std::size_t j=0;j<i;j++)
                    {
                        std::destroy_at(std::launder(inline_slot(j)));
                    }
                    throw;
                }
            }
        }
        other.clear();
        return newSize;
    }

    // The prepared copy survives destruction of the old target's elements.
    void commit_copy(SmallVector& copy) noexcept(nothrow_inline_move)
    {
        if(copy.is_inline())
        {
            reset_inline();
            size_=move_inline_elements(copy);
        }
        else
        {
            replace_with_heap(copy.detach_heap());
        }
    }

    void assign_move(SmallVector& other) noexcept(nothrow_inline_move)
    {
        if(!other.is_inline())
        {
            // Old target elements may own the source container.
            replace_with_heap(other.detach_heap());
            return;
        }

        if(is_inline() && !empty() && !other.empty())
        {
            SmallVector staged(std::move(other));
            reset_inline();
            size_=move_inline_elements(staged);
            return;
        }

        const std::size_t newSize=move_inline_elements(other);
        reset_inline();
        size_=newSize;
    }

    // The caller owns the new block. Only its constructed prefix is rolled back here.
    void relocate_to_heap(T* newData)
    {
        std::size_t i=0;
        try
        {
            for(;i<size_;i++)
            {
                Trait::construct(alloc,newData+i,std::move_if_noexcept(*element_ptr(i)));
            }
        }
        catch(...)
        {
            for(std::size_t j=0;j<i;j++)
            {
                Trait::destroy(alloc,newData+j);
            }
            throw;
        }
    }

    template<typename... Args>
    T& grow(Args&&... args)
    {
        const std::size_t limit=Trait::max_size(alloc);
        if(capacity_>=limit)
        {
            throw std::length_error("SmallVector: emplace_back exceeds max_size");
        }

        const std::size_t newCapacity=capacity_>limit/2?limit:capacity_*2;
        const std::size_t newSize=size_+1;
        T* newData=Trait::allocate(alloc,newCapacity);
        T* tail=newData+size_;

        // Construct the tail while arguments may still refer to old elements.
        try
        {
            Trait::construct(alloc,tail,std::forward<Args>(args)...);
        }
        catch(...)
        {
            Trait::deallocate(alloc,newData,newCapacity);
            throw;
        }

        try
        {
            relocate_to_heap(newData);
        }
        catch(...)
        {
            Trait::destroy(alloc,tail);
            Trait::deallocate(alloc,newData,newCapacity);
            throw;
        }

        replace_with_heap({newData,newSize,newCapacity});
        return *tail;
    }

public:
    SmallVector() noexcept {}

    SmallVector(const SmallVector& other)
        requires std::is_copy_constructible_v<T>
    {
        if(other.size_<=N)
        {
            for(std::size_t i=0;i<other.size_;i++)
            {
                try
                {
                    std::construct_at(inline_slot(i),*other.element_ptr(i));
                }
                catch(...)
                {
                    for(std::size_t j=0;j<i;j++)
                    {
                        std::destroy_at(element_ptr(j));
                    }
                    throw;
                }
            }
            size_=other.size_;
        }
        else
        {
            const std::size_t newCapacity=other.capacity_;
            T* newData=Trait::allocate(alloc,newCapacity);
            for(std::size_t i=0;i<other.size_;i++)
            {
                try
                {
                    std::construct_at(newData+i,*other.element_ptr(i));
                }
                catch(...)
                {
                    for(std::size_t j=0;j<i;j++)
                    {
                        std::destroy_at(newData+j);
                    }
                    Trait::deallocate(alloc,newData,newCapacity);
                    throw;
                }
            }
            adopt_heap({newData,other.size_,newCapacity});
        }
    }

    SmallVector& operator=(const SmallVector& other)
        requires std::is_copy_constructible_v<T>
    {
        if(this==&other)
        {
            return *this;
        }

        SmallVector copy(other);
        commit_copy(copy);
        return *this;
    }

    SmallVector(SmallVector&& other)
        noexcept(nothrow_inline_move)
        requires (std::is_copy_constructible_v<T> || std::is_move_constructible_v<T>)
    {
        if(other.is_inline())
        {
            size_=move_inline_elements(other);
        }
        else
        {
            adopt_heap(other.detach_heap());
        }
    }

    SmallVector& operator=(SmallVector&& other)
        noexcept(nothrow_inline_move)
        requires (std::is_copy_constructible_v<T> || std::is_move_constructible_v<T>)
    {
        if(this==&other)
        {
            return *this;
        }

        if constexpr(nothrow_inline_move)
        {
            assign_move(other);
        }
        else
        {
            try
            {
                assign_move(other);
            }
            catch(...)
            {
                reset_inline();
                throw;
            }
        }
        return *this;
    }

    ~SmallVector()
    {
        release_storage();
    }

    std::size_t size() const noexcept { return size_; }

    std::size_t capacity() const noexcept { return capacity_; }

    bool empty() const noexcept { return size_==0; }

    T* data() noexcept { return data_; }

    const T* data() const noexcept { return data_; }

    bool is_inline() const noexcept
    { return static_cast<const void*>(data_)==static_cast<const void*>(buffer); }

    T& operator[](std::size_t i) noexcept { return *element_ptr(i); }

    const T& operator[](std::size_t i) const noexcept { return *element_ptr(i); }

    T& front() noexcept { return *element_ptr(0); }

    const T& front() const noexcept { return *element_ptr(0); }

    T& back() noexcept { return *element_ptr(size_-1); }

    const T& back() const noexcept { return *element_ptr(size_-1); }

    using iterator=T*;
    using const_iterator=const T*;

    iterator begin() noexcept { return data_; }

    const_iterator begin() const noexcept { return data_; }

    iterator end() noexcept { return data_+size_; }

    const_iterator end() const noexcept { return data_+size_; }

    const_iterator cbegin() const noexcept { return begin(); }

    const_iterator cend() const noexcept { return end(); }

    void reserve(std::size_t n)
    {
        if(n>Trait::max_size(alloc))
        {
            throw std::length_error("SmallVector: reserve exceeds max_size");
        }

        if(n<=capacity_)
        {
            return;
        }

        if constexpr(!can_relocate_to_heap)
        {
            if(!empty())
            {
                throw std::length_error("SmallVector: reserve cannot relocate this element type");
            }
        }

        T* newData=Trait::allocate(alloc,n);
        if constexpr(can_relocate_to_heap)
        {
            try
            {
                relocate_to_heap(newData);
            }
            catch(...)
            {
                Trait::deallocate(alloc,newData,n);
                throw;
            }
        }
        replace_with_heap({newData,size_,n});
    }

    template<typename... Args>
    T& emplace_back(Args&&... args)
    {
        if(size_==capacity_)
        {
            if constexpr(can_relocate_to_heap)
            {
                return grow(std::forward<Args>(args)...);
            }
            else
            {
                throw std::length_error("SmallVector: emplace_back cannot relocate this element type");
            }
        }

        T* slot=is_inline()?inline_slot(size_):data_+size_;
        auto* ptr=std::construct_at(slot,std::forward<Args>(args)...);
        size_++;
        return *ptr;
    }

    void push_back(const T& value)
    {
        emplace_back(value);
    }

    void push_back(T&& value)
    {
        emplace_back(std::move(value));
    }

    void pop_back() noexcept
    {
        std::destroy_at(element_ptr(--size_));
    }

    void clear() noexcept
    {
        for(std::size_t i=0;i<size_;i++)
        {
            std::destroy_at(element_ptr(i));
        }
        size_=0;
    }
};

}
