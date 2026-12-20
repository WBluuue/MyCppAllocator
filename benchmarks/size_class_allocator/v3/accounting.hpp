#pragma once
#include "allocation.hpp"
namespace experiment
{
struct Span
{
    size_t bytes,align,id,b=0,used=0;
};
struct Upstream final:Resource
{
    std::map<uintptr_t,Span> spans;
    std::map<std::pair<size_t,size_t>,size_t> shapes;
    size_t calls=0,frees=0,total=0,current=0,peak=0;
    void* do_allocate(size_t b,size_t a) override
    {
        void* p=system_resource()->allocate(b,a);
        check(uintptr_t(p)%a==0 && spans.emplace(uintptr_t(p),Span{b,a,++calls}).second,"new span");
        total+=b;current+=b;peak=std::max(peak,current);++shapes[{b,a}];
        return p;
    }
    void do_deallocate(void* p,size_t b,size_t a) override
    {
        auto& s=spans.at(uintptr_t(p));
        check(s.bytes==b && s.align==a && !s.used,"free shape or live storage");
        spans.erase(uintptr_t(p));current-=b;++frees;
        system_resource()->deallocate(p,b,a);
    }
    bool do_is_equal(const Resource& r)const noexcept override{return this==&r;}
    auto locate(const void* p)const
    {
        auto it=spans.upper_bound(uintptr_t(p));
        check(it!=spans.begin(),"missing span");
        --it;
        check(uintptr_t(p)-it->first<it->second.bytes,"outside span");
        return it;
    }
    void verify()const{check(!current && spans.empty() && calls==frees,"upstream leak");}
};
struct Audit final:Resource
{
    Upstream& up;
    Resource& target;
    std::unordered_map<void*,Request> live;
    std::map<std::pair<size_t,size_t>,size_t> requests;
    std::map<size_t,std::deque<size_t>> fifo;
    std::map<size_t,size_t> previous;
    size_t requested=0,blocks=0,bypass=0,bypass_live=0,requested_bypass=0;
    size_t filled=0,opened=0,switched=0,changes=0,allocs=0,pooled=0;
    Audit(Upstream& u,Resource& t):up(u),target(t){}
    void reset(){filled=opened=switched=changes=allocs=pooled=0;previous.clear();}
    void* do_allocate(size_t bytes,size_t a) override
    {
        Request r{bytes,a};
        void* p=target.allocate(bytes,a);
        check(p && uintptr_t(p)%a==0 && live.emplace(p,r).second,"alignment / duplicate live");
        ++allocs;++requests[{bytes,a}];
        auto base=up.locate(p)->first;
        auto& s=up.spans.at(base);
        auto b=block(r);
        if(!b)
        {
            check(base==uintptr_t(p) && s.bytes==std::max(size_t(1),bytes) && s.align==a,"bypass");
            bypass+=s.bytes;requested_bypass+=bytes;++bypass_live;
            return p;
        }
        ++pooled;
        const auto cap=capacity(b);
        auto offset=uintptr_t(p)-base;
        check(s.bytes==unit_bytes(b) && s.align==unit_align(b) && offset>=header &&
              (offset-header)%b==0 && offset+b<=s.bytes && s.used<cap,"layout");
        [[maybe_unused]] auto& q=fifo[b];
        if(!s.b)
        {
#ifndef OLD_POOL
            check(q.empty(),"premature growth");
            q.push_back(s.id);
#endif
            s.b=b;
        }
        check(s.b==b,"class mismatch");
#ifndef OLD_POOL
        check(!q.empty() && q.front()==s.id,"available order");
        check(uintptr_t(sc::PoolPage::from_block(p,b))==base,"lookup");
#endif
        auto& last=previous[b];
        if(last && last!=s.id) ++switched;
        last=s.id;
        ++s.used;
        if(s.used==cap)
        {
            ++filled;
#ifndef OLD_POOL
            q.pop_front();++changes;
#endif
        }
        blocks+=b;requested+=bytes;
        return p;
    }
    void do_deallocate(void* p,size_t bytes,size_t a) override
    {
        check(live.at(p)==Request{bytes,a},"sized return");
        live.erase(p);
        auto& s=up.spans.at(up.locate(p)->first);
        if(auto b=s.b)
        {
            check(s.used>0,"underflow");
            if(s.used==capacity(b))
            {
                ++opened;
#ifndef OLD_POOL
                auto& q=fifo[b];
                if(q.empty() || arm=="Head") ++changes;
                if(arm=="Head") q.push_front(s.id);
                else q.push_back(s.id);
#endif
            }
            --s.used;requested-=bytes;blocks-=b;
        }
        else {bypass-=s.bytes;requested_bypass-=bytes;--bypass_live;}
        target.deallocate(p,bytes,a);
    }
    bool do_is_equal(const Resource& r)const noexcept override{return this==&r;}
    void snapshot(string stage,size_t pairs=0)const
    {
        size_t units=0,empty=0,full=0,idle=0,reclaim=0,tail=0,occupied=0,locked=0;
        size_t bins[4]{};
        vector<std::pair<size_t,size_t>> distribution;
        for(auto& [base,s]:up.spans) if(s.b)
        {
            ++units;
            auto n=capacity(s.b);
            tail+=s.bytes-header-n*s.b;
            occupied+=s.used*s.b;
            idle+=(n-s.used)*s.b;
            if(!s.used){++empty;reclaim+=s.bytes;}
            else if(s.used==n) ++full;
            else
            {
                locked+=(n-s.used)*s.b;
                ++bins[(s.used*4-1)/n];
            }
            distribution.emplace_back(s.b,s.used);
        }
        check(blocks==occupied && requested<=blocks && blocks+idle+tail+units*header+bypass==up.current,"byte conservation");
        check(live.size()>=bypass_live && units+bypass_live==up.spans.size(),"unit conservation");
        cout<<"stage="<<stage<<" alloc_size="<<sizeof(Direct)<<" pmr_size="<<sizeof(PMR)
            <<" pool_size="<<pool_bytes<<" pools_size="<<20*pool_bytes
            <<" requested="<<requested<<" bypass_requested="<<requested_bypass<<" bypass="<<bypass
            <<" live="<<live.size()<<" bypass_live="<<bypass_live<<" blocks="<<blocks<<" rounding="<<(blocks-requested)
            <<" idle="<<idle<<" locked="<<locked<<" header="<<units*header<<" tail="<<tail
            <<" current="<<up.current<<" peak="<<up.peak<<" calls="<<up.calls<<" frees="<<up.frees
            <<" allocated_bytes="<<up.total<<" freed_bytes="<<up.total-up.current
            <<" units="<<units<<" empty="<<empty<<" full="<<full<<" partial="<<units-empty-full
            <<" reclaimable="<<reclaim<<" pairs="<<pairs<<" allocs="<<allocs<<" pooled="<<pooled
            <<" filled="<<filled<<" opened="<<opened<<" switches="<<switched<<" head_changes="<<changes;
        for(int i=0;i<4;++i) cout<<" partial"<<i<<"="<<bins[i];
        cout<<" sizes=";
        for(auto [shape,count]:up.shapes) cout<<shape.first<<':'<<shape.second<<':'<<count<<',';
        cout<<" occupancy=";
        for(auto [b,u]:distribution) cout<<b<<':'<<u<<',';
        cout<<'\n';
    }
};
void replay(const Case& c)
{
    Upstream up;
    PMR core(up);
    Audit a(up,core);
    const auto n=c.n;
    Plan p(c);
    vector<Live> live(n),reservoir;
    auto fill=[&]{for(size_t i=0;i<n;++i) live[i]=get(a,p.req[i]);};
    auto drain=[&]{for(auto i:p.order) put(a,live[i]);};
    auto churn=[&]
    {
        for(size_t i=0;i<length;++i) replace(a,live[p.pos[i]],p.req[i]);
    };
    if(c.mode=="Memory")
    {
        fill();a.snapshot("initial");
        size_t remain=n/2;
        if(c.order=="HighWater" || c.order=="LongLived") remain=n/32;
        auto order=c.order=="Half"?permutation(n):vector<size_t>(n);
        if(c.order!="Half") std::iota(order.begin(),order.end(),0);
        if(c.order=="LongLived") std::stable_partition(order.begin(),order.end(),[](size_t i){return i%32==0;});
        for(size_t i=remain;i<n;++i) put(a,live[order[i]]);
        a.snapshot("partial");
        for(size_t i=remain;i<n;++i) live[order[i]]=get(a,p.req[order[i]]);
        a.snapshot("refill");
        for(int i=0;i<8;++i) churn();
        a.snapshot("churn");
        drain();
    }
    else
    {
        const bool trans=c.mode=="Stable" || c.mode=="Flip";
        const bool batch=c.mode=="Warm" || c.mode=="Cold" || c.mode=="Fragmented";
        if(c.mode=="Fragmented")
        {
            for(size_t i=0;i<2*n;++i) reservoir.push_back(get(a,p.req[i]));
            for(size_t j=0;j<n;++j) put(a,reservoir[p.holes[j]]);
        }
        if(c.mode=="Churn" || trans) fill();
        auto pass=[&](bool report)
        {
            if(c.mode=="Interleaved")
                for(size_t i=0;i<length;++i) put(a,get(a,p.req[i]));
            else if(trans)
                for(size_t i=0;i<length;++i) replace(a,live.back(),p.req[i]);
            else if(batch)
            {
                fill();
                if(report) a.snapshot("peak",n);
                drain();
            }
            else churn();
        };
        if(c.mode!="Cold") pass(false);
        a.reset();
        auto before=up.calls;
        pass(true);
        if(trans)
        {
            check(up.calls==before,"transition growth");
#ifndef OLD_POOL
            check(a.filled==(c.mode=="Flip"?length:0) && a.opened==a.filled,"transition count");
#endif
        }
        cout<<"stage=activity growth="<<up.calls-before<<" hash="<<p.hash<<'\n';
        a.snapshot("steady",batch?n:length);
        if(c.mode=="Churn" || trans) drain();
        for(size_t j=n;j<reservoir.size();++j) put(a,reservoir[p.holes[j]]);
    }
    check(a.live.empty(),"live after drain");
    a.snapshot("drained");core.release();up.verify();a.snapshot("release");
}

void validate()
{
    check(sc::count==20,"classes");
    for(size_t a=1;a<=128;a*=2) for(size_t b=0;b<=513;++b)
    {
        auto i=sc::index(b,a);
        check((i==sc::count?0:sc::block_size(i))==block({b,a}),"mapping");
    }
    for(auto b:classes)
    {
        Upstream up;
        PMR core(up);
        Audit a(up,core);
        vector<Live> v;
        auto n=capacity(b);
        for(size_t i=0;i<4*n;++i)
        {
            auto x=get(a,{b,8});
            std::memset(x.p,int(i%251),b);
            v.push_back(x);
        }
        check(up.calls==4,"page count");
        vector<size_t> empty={n,3*n,0,2*n};
        for(auto i:empty) put(a,v[i]);
        for(size_t j=0;j<4;++j)
        {
            auto x=get(a,{b,8});
            auto i=arm=="Head" || arm=="V2"?empty[3-j]:empty[j];
            check(x.p==v[i].p,"reuse");
            std::memset(x.p,int(i%251),b);
        }
        for(size_t i=0;i<v.size();++i)
        {
            auto* data=static_cast<unsigned char*>(v[i].p);
            check(data[0]==i%251 && data[b-1]==i%251,"corrupt");
            put(a,v[i]);
        }
        core.release();up.verify();
        cout<<"block="<<b<<" capacity="<<n<<" bytes="<<unit_bytes(b)<<" header="<<header
            <<" tail="<<unit_bytes(b)-header-n*b<<" alignment="<<unit_align(b)<<'\n';
    }
}
} // namespace experiment
