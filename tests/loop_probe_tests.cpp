#include "modern_asio/loop_probe.hpp"
#include <cstdlib>
#include <random>
using namespace modern_asio;
int main(){
    for(unsigned rate:{44100u,48000u}){
        auto p=make_pulse(rate);
        std::vector<CapturePoint> samples;
        std::mt19937 random(1234);
        for(unsigned i=0;i<5000;++i)
            samples.push_back({std::uniform_real_distribution<float>(-0.0004f,0.0004f)(random),
                              5000000ULL+i*10000000ULL/rate});
        if(detect_delay_ms(samples,p,5000000,rate)>=0)std::abort();
        for(unsigned i=0;i<p.size();++i)samples[1200+i].sample-=p[i]*0.7f;
        auto ms=detect_delay_ms(samples,p,5000000,rate);
        if(std::fabs(ms-1200000.0/rate)>0.001)std::abort();
        samples[1400].qpc100=0;
        if(detect_delay_ms(samples,p,5000000,rate)>=0)std::abort();
    }
}
