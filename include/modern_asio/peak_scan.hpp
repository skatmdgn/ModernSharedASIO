#pragma once
#include <cstddef>
#include <cmath>
#include <algorithm>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif
namespace modern_asio {
struct PeakScan {float peak{};bool invalid{};};
inline PeakScan scan_peak(const float* p,std::size_t n) noexcept {
    PeakScan result{};
    if(!p)return result;
#if defined(_M_X64) || defined(__SSE2__)
    const auto signless=_mm_set1_epi32(0x7fffffff);
    const auto limit=_mm_set1_epi32(0x7f7fffff);
    auto peak=_mm_setzero_ps();
    auto bad=_mm_setzero_si128();
    for(;n>=4;p+=4,n-=4){
        const auto mag=_mm_and_si128(_mm_castps_si128(_mm_loadu_ps(p)),signless);
        const auto mask=_mm_cmpgt_epi32(mag,limit);
        bad=_mm_or_si128(bad,mask);
        peak=_mm_max_ps(peak,_mm_castsi128_ps(_mm_andnot_si128(mask,mag)));
    }
    float lanes[4];
    _mm_storeu_ps(lanes,peak);
    result.peak=*std::max_element(lanes,lanes+4);
    result.invalid=_mm_movemask_epi8(bad)!=0;
#endif
    for(;n;--n,++p){
        if(!std::isfinite(*p))result.invalid=true;
        else result.peak=std::max(result.peak,std::fabs(*p));
    }
    return result;
}
}
