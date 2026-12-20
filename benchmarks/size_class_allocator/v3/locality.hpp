#pragma once
#include "accounting.hpp"
namespace experiment
{
// Only the replay process collects addresses. STL payloads may sit inside a node.
using Address=std::pair<u64,const void*>;
void locality(const vector<Address>& seq,const Audit& audit,const string& order)
{
    std::array<size_t,64> os{},owner{};
    size_t same=0,same_os=0,last=0,last_os=0,windows=0,total_os=0,total_units=0;
    long double gap=0;
    uintptr_t previous=0;
    auto distinct=[](auto& x)
    {
        std::sort(x.begin(),x.end());
        return std::unique(x.begin(),x.end())-x.begin();
    };
    for(size_t i=0;i<seq.size();++i)
    {
        auto p=seq[i].second;
        auto id=audit.up.locate(p)->second.id;
        auto addr=uintptr_t(p),pg=addr/os_page;
        if(i)
        {
            gap+=addr>previous?addr-previous:previous-addr;
            same+=id==last;same_os+=pg==last_os;
        }
        previous=addr;last=id;last_os=pg;
        os[i%64]=pg;owner[i%64]=id;
        if(i%64==63)
        {
            ++windows;total_os+=distinct(os);total_units+=distinct(owner);
        }
    }
    cout<<"stage="<<order<<" windows="<<windows<<" os64="<<double(total_os)/windows
        <<" units64="<<double(total_units)/windows<<" gap="<<double(gap/(seq.size()-1))
        <<" same="<<double(same)/(seq.size()-1)<<" same_os="<<double(same_os)/(seq.size()-1)<<'\n';
}

template<class Walk>
void visit(const Case& c,u64 hash,Walk walk,Audit* audit,vector<Address>& seq,u64 goal)
{
    auto warm=walk();
    benchmark::DoNotOptimize(warm);
    auto sum=walk();
    check(sum==warm,"warmup unstable");
    if(audit)
    {
        check(seq.size()==c.n,"sequence size");
        u64 ref=42;
        for(auto [id,p]:seq){ref=mix(ref,id);check(p,"node");}
        check(ref==sum,"checksum");
        locality(seq,*audit,"visit");
        std::sort(seq.begin(),seq.end(),[](auto a,auto b){return a.first<b.first;});
        locality(seq,*audit,"creation");
        audit->snapshot("structure");
        cout<<"stage=requests shapes=";
        for(auto [r,count]:audit->requests)
            cout<<r.first<<':'<<r.second<<':'<<(block({r.first,r.second})?'P':'U')<<':'<<count<<',';
        cout<<'\n';
    }
    cout<<"stage=walk hash="<<hash<<" checksum="<<sum<<" warmup=2";
    if(!audit)
    {
        auto read=[&]
        {
            benchmark::ClobberMemory();
            auto x=walk();
            benchmark::DoNotOptimize(x);
        };
        Meter m(c.n,goal);
        m.timed(read);m.output();
        if(goal) count_events(c.n,true,[&](Counters& pm,size_t reps)
        {
            pm.enable(true);
            for(size_t i=0;i<reps;++i) read();
            pm.enable(false);
        });
        check(walk()==sum,"changed after traversal");
    }
    cout<<'\n';
}

template<size_t B> struct Node
{
    Node* next;
    u64 value;
    std::byte padding[B-sizeof(Node*)-sizeof(u64)];
};
template<size_t B> void nodes(const Case& c,Resource& mr,Audit* audit,u64 goal)
{
    using T=Node<B>;
    static_assert(sizeof(T)==B);
    const size_t n=c.n;
    auto holes=permutation(2*n);
    auto order=permutation(n,43);
    vector<size_t> slots(4*n);
    std::mt19937 rng(42);
    for(auto& i:slots) i=std::uniform_int_distribution<size_t>(0,n-1)(rng);
    u64 hash=42;
    digest(hash,holes);digest(hash,slots);digest(hash,order);
    vector<T*> keep,active(n);
    vector<Address> seq;
    auto get_node=[&](u64 v)
    {
        auto* ptr=static_cast<T*>(mr.allocate(B,alignof(T)));
        std::construct_at(ptr);
        ptr->value=v;
        return ptr;
    };
    auto drop=[&](T* ptr){std::destroy_at(ptr);mr.deallocate(ptr,B,alignof(T));};
    if(c.mode=="Fragmented")
    {
        keep.resize(2*n);
        for(size_t i=0;i<2*n;++i) keep[i]=get_node(i);
        for(size_t i=0;i<n;++i) drop(keep[holes[i]]);
    }
    if(audit) audit->reset();
    for(size_t i=0;i<n;++i) active[i]=get_node(i);
    if(c.mode=="Churned")
    {
        size_t id=n;
        for(auto i:slots)
        {
            drop(active[i]);
            active[i]=get_node(id++);
        }
        std::sort(active.begin(),active.end(),[](auto* a,auto* b){return a->value<b->value;});
    }
    auto at=[&](size_t i){return active[c.order=="Random"?order[i]:i];};
    for(size_t i=0;i<n;++i)
    {
        auto p=at(i);p->next=i+1==n?nullptr:at(i+1);
        if(audit) seq.emplace_back(p->value,p);
    }
    auto* head=at(0);
    visit(c,hash,[=]
    {
        u64 s=42;
        for(auto* p=head;p;p=p->next) s=mix(s,p->value);
        return s;
    },audit,seq,goal);
    for(auto* p:active) drop(p);
    for(size_t i=n;i<keep.size();++i) drop(keep[holes[i]]);
}
template<class C> void container(const Case& c,Resource& mr,Audit* audit,u64 goal)
{
    constexpr bool vec=std::is_same_v<C,std::pmr::vector<u64>>;
    constexpr bool list=std::is_same_v<C,std::pmr::list<u64>>;
    size_t n=c.n;
    auto holes=permutation(2*n),keys=permutation(n);
    auto slots=positions(n);
    u64 hash=42;digest(hash,holes);digest(hash,keys);digest(hash,slots);
    vector<Address> seq;
    C reservoir(&mr),items(&mr);
    if constexpr(vec)
    {
        items.reserve(n);
        for(size_t i=0;i<n;++i) items.push_back(i);
    }
    else
    {
        using It=typename C::iterator;
        vector<It> handles(2*n);
        auto insert=[&](C& x,size_t i,u64 id)
        {
            if constexpr(list) handles[i]=x.insert(x.end(),id);
            else handles[i]=x.emplace(i,id).first;
        };
        if(c.mode=="Fragmented")
        {
            if constexpr(requires{reservoir.reserve(n);}) reservoir.reserve(2*n);
            for(size_t i=0;i<2*n;++i) insert(reservoir,i,i);
            for(size_t i=0;i<n;++i) reservoir.erase(handles[holes[i]]);
        }
        if(audit) audit->reset();
        if constexpr(requires{items.reserve(n);}) items.reserve(n);
        for(size_t i=0;i<n;++i) insert(items,keys[i],i);
        if(c.mode=="Churned") for(size_t j=0;j<4*n;++j)
        {
            auto i=slots[j%length];
            items.erase(handles[i]);insert(items,i,n+j);
        }
    }
    check(items.size()==n,"container length");
    auto id=[](const auto& x)
    {
        if constexpr(vec || list) return x;
        else return x.second;
    };
    if(audit) for(const auto& item:items) seq.emplace_back(id(item),&item);
    visit(c,hash,[&]
    {
        u64 s=42;
        for(const auto& item:items) s=mix(s,id(item));
        return s;
    },audit,seq,goal);
}
void traverse(const Case& c,bool record,u64 goal)
{
    Upstream up;
    PMR core(record?static_cast<Resource&>(up):*system_resource());
    Audit tracker(up,core);
    Audit* a=record?&tracker:nullptr;
    Resource& mr=record?static_cast<Resource&>(tracker):static_cast<Resource&>(core);
    if(c.work=="Node64") nodes<64>(c,mr,a,goal);
    else if(c.work=="Node128") nodes<128>(c,mr,a,goal);
    else if(c.work=="Node320") nodes<320>(c,mr,a,goal);
    else if(c.work=="Vector") container<std::pmr::vector<u64>>(c,mr,a,goal);
    else if(c.work=="List") container<std::pmr::list<u64>>(c,mr,a,goal);
    else if(c.work=="Map") container<std::pmr::map<u64,u64>>(c,mr,a,goal);
    else if(c.work=="Unordered") container<std::pmr::unordered_map<u64,u64>>(c,mr,a,goal);
    else throw std::invalid_argument(c.work);
    core.release();up.verify();check(tracker.live.empty(),"node leak");
}
} // namespace experiment
