#include "modern_asio/peak_scan.hpp"
#include <random>
#include <vector>
#include <cstdlib>
int main(){
    std::mt19937 gen(512);
    std::vector<float> v(1026);
    for(unsigned k=0;k<4000;++k){
        unsigned n=gen()%1025;
        for(auto& x:v)x=std::uniform_real_distribution<float>(-2,2)(gen);
        if(k%3==0)v[gen()%v.size()]=NAN;
        if(k%4==0)v[gen()%v.size()]=-INFINITY;
        auto p=v.data()+(k%2);
        auto s=modern_asio::scan_peak(p,n);
        float peak=0;bool bad=false;
        for(unsigned i=0;i<n;++i){
            if(std::isfinite(p[i]))peak=std::max(peak,std::fabs(p[i]));
            else bad=true;
        }
        if(s.peak!=peak || s.invalid!=bad)std::abort();
    }
}
