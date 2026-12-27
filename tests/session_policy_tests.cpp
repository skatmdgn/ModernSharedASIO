#include "modern_asio/session_policy.hpp"
#include "modern_asio/producer_fill_policy.hpp"
#include <cstdlib>
using namespace modern_asio;
static_assert(session_block(0)==512 && session_block(768)==512);
static_assert(session_target(512,48000,2)==1024);
static_assert(session_target(512,48000,1)==512);
static_assert(session_target(128,48000,2)==640);
static_assert(session_target(256,44100,2)==768);
int main(){
    for(unsigned rate : {44100u,48000u})
    for(unsigned block : {128u,256u,512u,1024u})
    for(unsigned blocks : {1u,2u})
    for(unsigned ms : {3u,5u,10u}){
        auto target=session_target(block,rate,blocks);
        std::size_t queued=0;
        for(unsigned i=0;i<60000;++i){
            queued+=producer_blocks_to_fill(queued,32768,block,target,8)*block;
            auto frames=((i+1ULL)*ms*rate)/1000-(i*1ULL*ms*rate)/1000;
            if(queued<frames || queued>=target+block)std::abort();
            queued-=frames;
        }
    }
}
