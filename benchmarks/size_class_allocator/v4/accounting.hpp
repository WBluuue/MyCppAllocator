#pragma once
#include "timing.hpp"

namespace experiment
{
struct Span
{
    size_t bytes,alignment,id,block=0,used=0;
};
struct Upstream final:Resource
{
    std::map<uintptr_t,Span> spans;
    size_t calls=0,frees=0,total=0,current=0,peak=0,last_freed=0;
    bool fail=false;
    void* do_allocate(size_t b,size_t a)override
    {
        if(fail){fail=false;throw std::bad_alloc();}
        void* p=system_resource()->allocate(b,a);
        check(uintptr_t(p)%a==0 && spans.emplace(uintptr_t(p),Span{b,a,++calls}).second,"new span");
        total+=b;current+=b;peak=std::max(peak,current);
        return p;
    }
    void do_deallocate(void* p,size_t b,size_t a)override
    {
        auto it=spans.find(uintptr_t(p));
        check(it!=spans.end(),"duplicate or foreign upstream return");
        const auto s=it->second;
        check(s.bytes==b && s.alignment==a && s.used==0,"return shape or occupied page");
        spans.erase(it);current-=b;++frees;last_freed=s.id;
        system_resource()->deallocate(p,b,a);
    }
    bool do_is_equal(const Resource& r)const noexcept override{return this==&r;}
    auto locate(const void* ptr)const
    {
        auto it=spans.upper_bound(uintptr_t(ptr));
        check(it!=spans.begin(),"missing span");
        --it;
        check(uintptr_t(ptr)-it->first<it->second.bytes,"outside span");
        return it;
    }
    bool owns(size_t id)const
    {
        return std::any_of(spans.begin(),spans.end(),[&](auto& item){return item.second.id==id;});
    }
    void verify()const{check(!current && spans.empty() && calls==frees,"upstream leak");}
};

struct Audit final:Resource
{
    Upstream& up;
    Resource& target;
    std::map<uintptr_t,Request> live;
    std::map<size_t,std::deque<size_t>> available,empty;
    size_t requested=0,blocks=0,bypass=0,bypass_requested=0,bypass_live=0;
    size_t full_to_partial=0,partial_to_full=0,partial_to_empty=0,empty_reused=0;
    size_t page_allocs=0,reclaimed=0,reclaimed_bytes=0,allocs=0,returns=0;
    Audit(Upstream& u,Resource& t):up(u),target(t){}
    void* do_allocate(size_t bytes,size_t a)override
    {
        const Request r{bytes,a};
        const auto b=block(r);
        const auto before=up.calls;
        size_t expected=0;
        bool from_empty=false;
        if(b)
        {
            const auto& q=available[b];
            if(!q.empty())expected=q.front();
            else if(!unlimited && !empty[b].empty())
            {
                expected=empty[b].front();
                from_empty=true;
            }
        }
        void* p=target.allocate(bytes,a);
        // Validate overlap at the actual block granularity, including zero-size requests.
        const auto reserved=b?b:std::max(size_t{1},bytes);
        const auto addr=uintptr_t(p);
        auto next=live.lower_bound(addr);
        check(p && addr%a==0 && (next==live.end() || next->first-addr>=reserved),"allocation bounds");
        if(next!=live.begin())
        {
            auto prev=std::prev(next);
            auto size=block(prev->second);
            if(!size)size=std::max(size_t{1},prev->second.bytes);
            check(addr-prev->first>=size,"overlapping live blocks");
        }
        check(live.emplace(addr,r).second,"duplicate allocation");
        ++allocs;
        const auto base=up.locate(p)->first;
        auto& s=up.spans.at(base);
        if(!b)
        {
            check(base==addr && s.bytes==reserved && s.alignment==a && up.calls==before+1,"bypass");
            bypass+=s.bytes;bypass_requested+=bytes;++bypass_live;
            return p;
        }
        const auto cap=capacity(b);
        auto offset=addr-base;
        check(s.bytes==unit_bytes(b) && s.alignment==unit_align(b) && offset>=header &&
              (offset-header)%b==0 && offset+b<=s.bytes && s.used<cap,"page geometry");
        check(uintptr_t(sc::PoolPage::from_block(p,b))==base,"mask lookup");
        auto& q=available[b];
        if(!expected)
        {
            check(up.calls==before+1 && s.id==up.calls && !s.block,"unnecessary or missing growth");
            s.block=b;q.push_back(s.id);++page_allocs;
        }
        else
        {
            check(up.calls==before && s.id==expected && s.block==b,"partial/empty priority or FIFO");
            if(from_empty)
            {
                empty[b].pop_front();
                q.push_back(s.id);
            }
            if(!s.used)++empty_reused;
        }
        check(!q.empty() && q.front()==s.id,"available head");
        ++s.used;
        if(s.used==cap){q.pop_front();++partial_to_full;}
        blocks+=b;requested+=bytes;
        return p;
    }
    void do_deallocate(void* p,size_t bytes,size_t a)override
    {
        const auto addr=uintptr_t(p);
        check(live.at(addr)==Request{bytes,a},"sized return");
        live.erase(addr);++returns;
        auto& s=up.spans.at(up.locate(p)->first);
        const auto before=up.frees;
        size_t destroyed=0;
        size_t destroy_bytes=0;
        if(auto b=s.block)
        {
            check(s.used>0,"page underflow");
            auto& q=available[b];
            if(s.used==capacity(b)){q.push_back(s.id);++full_to_partial;}
            --s.used;
            requested-=bytes;blocks-=b;
            if(!s.used)
            {
                ++partial_to_empty;
                if(!unlimited)
                {
                    auto pos=std::find(q.begin(),q.end(),s.id);
                    check(pos!=q.end(),"empty must be in partial list");
                    q.erase(pos);
                    auto& e=empty[b];
                    if(e.size()<limit)e.push_back(s.id);
                    else if(keep_new)
                    {
                        check(e.size()==1,"KeepNew cache");
                        destroyed=e.front();e.pop_front();e.push_back(s.id);
                        destroy_bytes=s.bytes;
                    }
                    else {destroyed=s.id;destroy_bytes=s.bytes;}
                }
            }
        }
        else
        {
            bypass-=s.bytes;bypass_requested-=bytes;--bypass_live;
            destroyed=s.id;
        }
        target.deallocate(p,bytes,a);
        // No access to the Span reference after target deallocation.
        if(destroyed)
        {
            check(up.frees==before+1 && up.last_freed==destroyed,"reclamation identity");
            if(destroy_bytes){++reclaimed;reclaimed_bytes+=destroy_bytes;}
        }
        else check(up.frees==before,"unexpected free");
    }
    bool do_is_equal(const Resource& r)const noexcept override{return this==&r;}
    void snapshot(string stage)const
    {
        size_t count=0,empties=0,full=0,idle=0,empty_bytes=0,tail=0,occupied=0,locked=0;
        std::map<size_t,size_t> empty_counts;
        vector<string> occupancy;
        for(auto& [base,s]:up.spans)if(s.block)
        {
            ++count;
            const auto cap=capacity(s.block);
            tail+=s.bytes-header-cap*s.block;
            occupied+=s.used*s.block;idle+=(cap-s.used)*s.block;
            auto q=available.find(s.block);
            auto e=empty.find(s.block);
            bool in_available=q!=available.end() && std::count(q->second.begin(),q->second.end(),s.id)==1;
            bool in_empty=e!=empty.end() && std::count(e->second.begin(),e->second.end(),s.id)==1;
            if(!s.used)
            {
                ++empties;empty_bytes+=s.bytes;++empty_counts[s.block];
                check(unlimited?(in_available && !in_empty):(!in_available && in_empty),"empty membership");
            }
            else if(s.used==cap){++full;check(!in_available && !in_empty,"full membership");}
            else {locked+=(cap-s.used)*s.block;check(in_available && !in_empty,"partial membership");}
            occupancy.push_back(std::to_string(s.id)+":"+std::to_string(base)+":"+std::to_string(s.block)+":"+std::to_string(s.used));
        }
        for(auto [b,k]:empty_counts)check(k<=limit,"retention limit");
        check(blocks==occupied && requested<=blocks &&
              blocks+idle+tail+count*header+bypass==up.current,"byte conservation");
        check(live.size()>=bypass_live && count+bypass_live==up.spans.size(),"unit conservation");
        if(live.empty() && !unlimited)
            check(up.current<=limit*98304,"all-class empty bound");
        cout<<"stage="<<stage<<" alloc_size="<<sizeof(Direct)<<" pmr_size="<<sizeof(PMR)<<" pool_size="<<pool_bytes
            <<" requested="<<requested<<" blocks="<<blocks<<" rounding="<<blocks-requested
            <<" bypass_requested="<<bypass_requested<<" bypass="<<bypass<<" live="<<live.size()
            <<" idle="<<idle<<" locked="<<locked<<" header="<<count*header<<" tail="<<tail
            <<" current="<<up.current<<" peak="<<up.peak<<" calls="<<up.calls<<" frees="<<up.frees
            <<" allocated_bytes="<<up.total<<" freed_bytes="<<up.total-up.current
            <<" pages="<<count<<" empty="<<empties<<" full="<<full<<" partial="<<count-empties-full
            <<" empty_bytes="<<empty_bytes<<" page_allocs="<<page_allocs<<" reclaimed="<<reclaimed
            <<" reclaimed_bytes="<<reclaimed_bytes<<" full_to_partial="<<full_to_partial
            <<" partial_to_full="<<partial_to_full<<" partial_to_empty="<<partial_to_empty
            <<" empty_reused="<<empty_reused<<" allocs="<<allocs<<" returns="<<returns
            <<" occupancy=";
        for(const auto& item:occupancy)cout<<item<<',';
        cout<<'\n';
    }
    void drain_live()
    {
        while(!live.empty())
        {
            auto [addr,r]=*live.begin();
            deallocate(reinterpret_cast<void*>(addr),r.bytes,r.alignment);
        }
    }
    void finish(PMR& core)
    {
        check(live.empty(),"live records after drain");
        snapshot("drain");
        core.release();
        up.verify();
        available.clear();empty.clear();
        snapshot("release");
    }
};
void replay(const Case& c)
{
    Plan p(c);
    Upstream up;
    PMR core(up);
    Audit audit(up,core);
    vector<Live> live(controlled(c) && c.mode!="Regrow"?2*capacity(p.req.front().bytes):c.n);
    audit.snapshot("initial");
    if(controlled(c))
    {
        vector<unsigned char> scratch(256*1024,7);
        fixture(audit,c,p,live,scratch,[](auto op){op();},[&](const char* stage){audit.snapshot(stage);});
        audit.drain_live();
    }
    else if(c.mode=="Memory")
    {
        fill(audit,p,live);
        audit.snapshot("peak");
        for(size_t k=p.remain;k<c.n;++k)put(audit,live[p.order[k]]);
        audit.snapshot("drawdown");
        audit.snapshot("idle");
        for(size_t k=p.remain;k<c.n;++k)
        {
            auto i=p.order[k];live[i]=get(audit,p.req[i]);
        }
        audit.snapshot("regrowth");
        drain(audit,live);
    }
    else
    {
        warm(audit,c,p,live);
        audit.snapshot("warm");
        const auto prior_allocs=up.calls,prior_frees=up.frees,prior_empty=audit.partial_to_empty,prior_reuse=audit.empty_reused;
        // Record the peak of a timed-like batch separately from the drained state.
        if(batch(c))
        {
            fill(audit,p,live);audit.snapshot("peak");drain(audit,live);
            if(c.mode=="Repeated" || c.mode=="Cycle")
                for(int i=0;i<3;++i)pass(audit,c,p,live);
        }
        else if(c.mode=="Churn")
        {
            for(int i=0;i<8;++i)pass(audit,c,p,live);
        }
        else pass(audit,c,p,live);
        audit.snapshot("steady");
        if(c.mode=="NonEmpty" || c.mode=="Retained")
        {
            check(up.calls==prior_allocs && up.frees==prior_frees,"controlled path growth");
            check(audit.partial_to_empty-prior_empty==(c.mode=="Retained"?length:0),"controlled transition count");
            check(audit.empty_reused-prior_reuse==(c.mode=="Retained"?length:0),"controlled reuse count");
        }
        if(replacement(c))drain(audit,live);
    }
    audit.finish(core);
    cout<<"hash="<<p.hash<<'\n';
}

void validate()
{
    for(auto b:classes)
    {
        Upstream up;
        PMR core(up);
        Audit audit(up,core);
        vector<Live> blocks;
        const size_t n=capacity(b);
        check(n>1,"capacity");
        // Exercise the largest retained queue, FIFO reuse and replacement identity.
        for(size_t i=0;i<10*n;++i)
        {
            auto x=get(audit,{b,8});
            std::memset(x.p,int(i%251),b);
            blocks.push_back(x);
        }
        check(up.calls==10,"page growth");
        auto ordering=permutation(10);
        for(auto page:ordering)
            for(size_t i=0;i<n;++i)
            {
                auto k=page*n+i;
                auto* data=static_cast<unsigned char*>(blocks[k].p);
                check(data[0]==k%251 && data[b-1]==k%251,"live payload");
                put(audit,blocks[k]);
            }
        check(up.spans.size()==std::min(size_t{10},limit),"retained limit");
        audit.snapshot("validated_retention");
        for(size_t i=0;i<10*n;++i)blocks[i]=get(audit,{b,8});
        up.fail=true;
        bool caught=false;
        try{(void)get(audit,{b,8});}catch(const std::bad_alloc&){caught=true;}
        check(caught && !up.fail,"upstream failure");
        for(auto x:blocks)put(audit,x);
        audit.finish(core);
        core.release();up.verify();
    }
    // All classes coexist and drain, with exact V4 bound and unpooled ownership.
    Upstream up;
    PMR core(up);
    Audit audit(up,core);
    vector<Live> live;
    for(auto b:classes)
        for(size_t i=0;i<=capacity(b);++i)live.push_back(get(audit,{b,8}));
    auto large=get(audit,{1025,128});
    std::memset(large.p,0x5a,large.r.bytes);
    for(auto x:live)put(audit,x);
    check(static_cast<unsigned char*>(large.p)[1024]==0x5a,"unpooled payload");
    put(audit,large);
    if(arm=="E1" || arm=="L1" || keep_new)check(up.current==98304,"96 KiB bound");
    audit.snapshot("validated_all_classes");
    audit.finish(core);
}
}
