#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
namespace modern_asio {
// A short windowed sweep for electrical loopback. Analysis is offline.
using Pulse=std::array<float,512>;
inline Pulse make_pulse(unsigned rate) {
    Pulse p{};
    constexpr double pi=3.141592653589793;
    for(unsigned i=0;i<p.size();++i){
        const auto x=double(i)/p.size();
        p[i]=static_cast<float>(0.01*(1-std::cos(2*pi*x))*
            std::sin(2*pi*i*(600+4100*x)/rate));
    }
    return p;
}
struct CapturePoint {float sample;std::uint64_t qpc100;};
inline double detect_delay_ms(const std::vector<CapturePoint>& points,const Pulse& pulse,
                              std::uint64_t trigger,unsigned rate) {
    if(!trigger || !rate)return -1;
    double reference=0;
    for(auto v:pulse)reference+=v*v;
    double best=0;
    std::uint64_t arrival=0;
    for(std::size_t i=0;i+pulse.size()<=points.size();++i){
        const auto t=points[i].qpc100;
        if(t<trigger || t-trigger>5000000)continue;
        double total=0,cross=0;
        for(std::size_t j=0;j<pulse.size();++j){
            const double v=points[i+j].sample;
            total+=v*v;
            cross+=v*pulse[j];
        }
        if(total<1e-7 || !std::isfinite(total))continue;
        const double match=std::fabs(cross)/std::sqrt(reference*total);
        if(match<0.60 || match<=best)continue;
        bool valid=true;
        for(std::size_t j=1;j<pulse.size();++j){
            auto current=points[i+j].qpc100;
            if(!current || current<=points[i+j-1].qpc100 ||
               std::abs(double(current-t)-j*10000000.0/rate)>5000) {valid=false;break;}
        }
        if(valid){best=match;arrival=t;}
    }
    return arrival?double(arrival-trigger)/10000.0:-1;
}
}
