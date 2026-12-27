#include "modern_asio/callback_pacing.hpp"
#include "modern_asio/session_policy.hpp"
#include <cstdlib>
#include <cstdint>
#define CHECK(x) do {if(!(x))std::abort();}while(false)
int main(){
    for(unsigned rate:{44100u,48000u})for(unsigned block:{128u,256u}){
        const auto period=(1000000000ULL*block+rate/2)/rate;
        modern_asio::CallbackPacing late(block,rate);
        late.started(1,false);
        CHECK(late.delay(1)==period);
        const auto stall=period*100;
        CHECK(!late.delay(stall));
        late.started(stall,true);
        CHECK(late.delay(stall)>=period*3/4);
        for(unsigned ms:{3u,5u,10u}){
            modern_asio::CallbackPacing pace(block,rate);
            auto target=modern_asio::session_target(block,rate,2);
            std::uint64_t queued=0,now=0,prev=0,produced=0,consumed=0,scheduled=0;
            for(unsigned i=1;i<=6000;++i){
                const auto event=i*ms*1000000ULL;
                while(queued<target){
                    auto tick=now+pace.delay(now)+(produced%11)*9000;
                    if(tick+300000>=event)break;
                    CHECK(!prev || tick-prev>=period*3/4);
                    pace.started(tick,queued<block);
                    prev=tick;
                    now=tick+300000;
                    queued+=block;
                    produced+=block;
                }
                const auto demand=i*1ULL*ms*rate/1000-scheduled;
                scheduled+=demand;
                if (i==1 && queued<demand) { now=event; continue; }
                CHECK(queued>=demand && queued<target+block);
                queued-=demand;
                consumed+=demand;
                CHECK(produced-consumed==queued);
                now=event;
            }
        }
    }
}
