// Run the real producer with a synthetic ASIO host and a memory sink.
// No physical audio endpoint, registration or registry writes required.
#include "../src/asio_com_driver.cpp"
#include <cstdlib>
#define REQUIRE(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(false)
namespace {
ASIOBufferInfo channels[2]{};
long block=0, count=0, resets=0;
long host_message(long selector,long,void*,double*){
    if(selector!=kAsioResetRequest)return 0;
    ++resets;
    return 1;
}
void host_fill(long half,ASIOBool){
    REQUIRE(half==(count&1));
    ++count;
    for(int c=0;c<2;++c){
        auto* plane=static_cast<float*>(channels[c].buffers[half]);
        for(long i=0;i<block;++i)plane[i]=(c?-1.f:1.f)*float(count*1024+i)/131072.f;
    }
}
struct TestHost {
    static void run(unsigned rate){
        Driver d;
        d.initialized_=true; d.rate_=rate;
        ASIOCallbacks cb{};
        cb.bufferSwitch=host_fill;
        cb.asioMessage=host_message;
        channels[1].channelNum=1;
        REQUIRE(d.createBuffers(channels,2,300,&cb)==ASE_InvalidParameter);
        long sizes[]={512,128,256,1024,128,512};
        for(auto n:sizes){
            block=n; count=0;
            REQUIRE(d.createBuffers(channels,2,n,&cb)==ASE_OK);
            REQUIRE(d.frames_==n);
            const long next=n==128?1024:128;
            int before=resets;
            REQUIRE(d.request_block(next) && resets==before+1);
            REQUIRE(d.frames_==n);
            long low,high,pref,step;
            REQUIRE(d.getBufferSize(&low,&high,&pref,&step)==ASE_OK);
            REQUIRE(low==128 && high==1024 && step==-1 && pref==next);
            float out[2048]{};
            for(long j=0;j<64;++j){
                REQUIRE(d.produce_one_block());
                REQUIRE(d.fifo_.pop(out,n)==static_cast<std::size_t>(n));
                for(long i=0;i<n;++i){
                    const float expected=j?float(j*1024+i)/131072.f:0.f;
                    REQUIRE(out[2*i]==expected && out[2*i+1]==-expected);
                }
                REQUIRE(d.callback_timeline_.current()==(j+1)*n);
            }
            REQUIRE(d.disposeBuffers()==ASE_OK);
        }
        cb.asioMessage=nullptr;
        REQUIRE(d.createBuffers(channels,2,512,&cb)==ASE_OK);
        REQUIRE(!d.request_block(256) && d.frames_==512);
        REQUIRE(d.disposeBuffers()==ASE_OK);
    }
};
}
int main(){TestHost::run(44100);TestHost::run(48000);}
