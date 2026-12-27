#include "modern_asio/output_timing.hpp"
#include <cstdlib>
#include <cstdio>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"failed line %d\n",__LINE__);std::abort();}}while(false)
using namespace modern_asio;
int main(){
    CHECK(corrected_delay(960,48,48000)==1008);
    CHECK(corrected_delay(960,-48,48000)==912);
    CHECK(corrected_delay(960,-960,48000)==960);
    CHECK(corrected_delay(960,INT32_MIN,48000)==960);
    CHECK(corrected_delay(960,16000,48000)==960);
    OutputTiming timing;
    for(unsigned rate:{44100u,48000u})for(unsigned b:{128u,256u,512u,1024u}){
        CalibrationWindow w;
        DelayReading ok{2*b,10,31};
        CHECK(!w.ready(5*rate-1,0,rate,b,ok));
        CHECK(!w.ready(5*rate,0,rate,b,{2*b,10,30}));
        CHECK(!w.ready(5*rate,0,rate,b,{b-1,10,63}));
        CHECK(!w.ready(5*rate,0,rate,b,{2*b,rate/200+1,63}));
        CHECK(w.ready(5*rate,0,rate,b,ok));
        CHECK(!w.ready(6*rate,1,rate,b,ok));
        CHECK(!w.ready(11*rate-1,1,rate,b,ok));
        CHECK(w.ready(11*rate,1,rate,b,ok));
        w={};
        CHECK(!w.ready(rate,0,rate,b,ok));
        timing.reset_stream();
        for(unsigned n=0;n<2000;++n){
            const auto ns=1000000000ULL+n*1000000ULL;
            timing.mark(n,ns);
            const ClockObservation c{rate*8u,rate*8u,ns/100+100000};
            const auto read=(n+1ULL)*b+n%b;
            CHECK(timing.measure(0,b,c,rate,rate)==0);
            const auto delay=timing.measure(read,b,c,rate+2*b+n%b,rate);
            CHECK(delay==rate/100+2*b);
            timing.record(n%30?delay:delay+400);
        }
        auto s=timing.snapshot();
        CHECK(s.reliable(rate) && s.median==rate/100+2*b && s.samples==63);
        timing.reset_stream();
        CHECK(!timing.snapshot().reliable(rate));
    }
    CHECK(!presentation_delay(1,{},1,0,48000));
    CHECK(!presentation_delay(20000,{10,48000,100},12,0,48000));
    CHECK(!presentation_delay(10000,{13,48000,100},12,0,48000));
    for(unsigned i=0;i<50;++i)timing.record(i%2?1500:500);
    CHECK(!timing.snapshot().reliable(48000));
    CHECK(next_reserve(0,48000,48000,128,7,5)==0);
    CHECK(next_reserve(0,480000,48000,128,1,1)==0);
    CHECK(next_reserve(0,480000,48000,128,3,1)==1);
    CHECK(next_reserve(2,480000,48000,128,8,9)==2);
    CHECK(next_reserve(1,480000,48000,512,8,9)==1);
    CHECK(next_reserve(1,48000*180,48000,256,0,0)==0);
}
