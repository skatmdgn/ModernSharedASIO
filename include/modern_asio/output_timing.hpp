#pragma once
#include "modern_asio/clock_observation.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstddef>

namespace modern_asio {
// FIFO block zero is the ASIO pre-roll half. FIFO block n+1 is the
// result of callback n. The read cursor excludes inserted device silence.
struct DelayReading {
    unsigned median{}, spread{}, samples{};
    bool reliable(unsigned rate) const noexcept {
        return samples>=31 && median>0 && median<=rate/2 && spread<=rate/200;
    }
};

inline unsigned presentation_delay(std::uint64_t callback_ns, ClockObservation position,
                                   std::uint64_t submitted, unsigned offset, unsigned rate) noexcept {
    std::uint64_t played=0;
    if(!callback_ns || !position.device_ticks || !position.qpc_100ns ||
       !device_ticks_to_frames(position,rate,played) || played>submitted ||
       submitted-played>rate/2 || offset>rate) return 0;
    const auto start=callback_ns/100;
    if(position.qpc_100ns<start || position.qpc_100ns-start>5000000) return 0;
    const auto elapsed=((position.qpc_100ns-start)*rate+5000000)/10000000;
    const auto age=elapsed+(submitted-played);
    return age>offset && age-offset<=rate/2 ? static_cast<unsigned>(age-offset) : 0;
}

inline unsigned corrected_delay(unsigned clock,int correction,unsigned rate) noexcept {
    auto result=static_cast<std::int64_t>(clock)+correction;
    const auto limit=static_cast<std::int64_t>(rate/4);
    if(correction < -limit || correction>limit || result<=0)return clock;
    return static_cast<unsigned>(result);
}

class OutputTiming {
    // 32768 frames at the minimum block size occupy 256 slots. The
    // timeline is published before the SPSC write cursor is released.
    std::array<std::atomic<std::uint64_t>,512> stamps_{};
    std::array<std::atomic<unsigned>,63> values_{};
public:
    void reset_stream() noexcept {
        for(auto& v:values_)v.store(0,std::memory_order_relaxed);
        count_=0;
    }
    void mark(std::uint64_t callback_index,std::uint64_t ns) noexcept {
        stamps_[callback_index%stamps_.size()].store(ns,std::memory_order_release);
    }
    unsigned measure(std::uint64_t read,unsigned block,ClockObservation clock,
                     std::uint64_t submitted,unsigned rate) const noexcept {
        if(!block || read<block)return 0;
        const auto stamp=stamps_[(read/block-1)%stamps_.size()].load(std::memory_order_acquire);
        return presentation_delay(stamp,clock,submitted,static_cast<unsigned>(read%block),rate);
    }
    void record(unsigned frames) noexcept {
        if(frames)values_[count_++%values_.size()].store(frames,std::memory_order_relaxed);
    }
    // Never sort on the render or ASIO producer threads.
    DelayReading snapshot() const noexcept {
        std::array<unsigned,63> sorted{};
        unsigned n=0;
        for(const auto& v:values_){
            const auto x=v.load(std::memory_order_relaxed);
            if(x)sorted[n++]=x;
        }
        if(!n)return {};
        std::sort(sorted.begin(),sorted.begin()+n);
        return {sorted[n/2],sorted[9*n/10]-sorted[n/10],n};
    }
private:
    unsigned count_{0};
};

// Called only on the control thread. A gap restarts the quiet interval.
struct CalibrationWindow {
    std::uint64_t last_misses{}, start{};
    bool ready(std::uint64_t submitted, std::uint64_t misses, unsigned rate,
               unsigned block, DelayReading reading) noexcept {
        if(misses!=last_misses || submitted<start){
            last_misses=misses;
            start=submitted;
            return false;
        }
        return rate && block && submitted-start>=5ULL*rate &&
               reading.reliable(rate) && reading.median>=block;
    }
};

// Keep the FIFO target fixed within each stream.
inline unsigned next_reserve(unsigned current, std::uint64_t audio_frames,
                             unsigned rate, unsigned block, std::uint64_t misses,
                             std::uint64_t over_budget) noexcept {
    if(!rate || !block || audio_frames<5ULL*rate)return current;
    const unsigned cap=block<=256 ? 2u : 1u;
    if(misses>=3)return std::min(current+1,cap);
    if(current && !misses && !over_budget && audio_frames>=180ULL*rate)return current-1;
    return current;
}
}
