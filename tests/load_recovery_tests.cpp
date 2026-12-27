#include "modern_asio/callback_pacing.hpp"
#include "modern_asio/output_timing.hpp"
#include "modern_asio/session_policy.hpp"
#include "modern_asio/producer_fill_policy.hpp"
#include <cstdio>
#include <cstdlib>
using namespace modern_asio;
struct Trial {unsigned missing{}, events{}, peak{};};
Trial simulate(unsigned block,unsigned reserve,unsigned delayed_us,unsigned period_ms,bool modern=true){
    // Deterministic event loop. Producer completion and WASAPI wakes are distinct.
    const unsigned rate=48000, period=48*period_ms;
    const auto target=session_target(block,rate,2)+reserve*block;
    const auto ns=1000000000ULL*block/rate;
    CallbackPacing pace(block,rate);
    unsigned queued=0, ordinal=0, left=0;
    bool pending=false,waiting=false;
    std::uint64_t now=0,finish=UINT64_MAX;
    Trial stats;
    StartupFill startup;
    auto schedule=[&](){
        if(!left && pending){
            pending=false;
            left=static_cast<unsigned>(producer_blocks_to_fill(queued,32768,block,target,8));
        }
        if(!left){finish=UINT64_MAX;return;}
        waiting=true;
        finish=now+(block<=256?pace.delay(now):0);
    };
    pending=true;
    schedule();
    for(unsigned event=1;event<=60000/period_ms;++event){
        const auto wake=event*period_ms*1000000ULL;
        while(finish<=wake){
            now=finish;
            if(waiting){
                waiting=false;
                pace.started(now,modern?rebuild_reserve(queued,target,block):queued<block);
                ++ordinal;
                finish=now+ns*3/5+(ordinal%97==0?delayed_us*1000ULL:0ULL);
                continue;
            }
            queued+=block;
            if(queued>=target+block)std::abort();
            stats.peak=std::max(stats.peak,queued);
            --left;
            schedule();
        }
        now=wake;
        if(modern && startup.defer(queued,period,block,rate))continue;
        if(!modern && event==1 && block<=256 && queued<period)continue;
        if(queued<period){
            if(event>1){stats.missing+=period-queued;++stats.events;}
            queued=0;
        }else queued-=period;
        pending=true;
        if(finish==UINT64_MAX)schedule();
    }
    return stats;
}
int main(){
    for(unsigned block:{128u,256u,512u,1024u}){
        for(unsigned ms:{5u,10u}){
            auto clean=simulate(block,0,0,ms);
            std::printf("clean %u ",clean.missing);
            auto before=simulate(block,0,12000,ms,false);
            auto initial=simulate(block,0,12000,ms);
            auto extra=next_reserve(0,60*48000,48000,block,initial.events,10);
            std::printf("initial %u ",initial.missing);
            auto after=simulate(block,extra,12000,ms);
            std::printf("%u %ums: missing %u => %u, reserve %u, peak %u => %u\n",
                block,ms,before.missing,after.missing,extra,before.peak,after.peak);
            auto extra2=next_reserve(extra,60*48000,48000,block,after.events,10);
            auto last=simulate(block,extra2,12000,ms);
            std::printf("  second restart: missing %u, reserve %u\n",last.missing,extra2);
            if(clean.missing || after.missing>before.missing || last.missing>after.missing ||
               (block<=256 && after.missing>=initial.missing))std::abort();
        }
    }
}
