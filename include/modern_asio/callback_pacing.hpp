#pragma once
#include <algorithm>
#include <cstdint>
#include <cstddef>
namespace modern_asio {
inline bool rebuild_reserve(std::size_t queued,std::size_t target,unsigned block) noexcept {
    return target>block && queued<target-block;
}
// Do not release half of the opening period. After at most two
// silent periods or 25 ms, report normal underruns even for a stalled host.
class StartupFill {
    unsigned waits_=0;
    std::uint64_t held_=0;
    bool ready_=false;
public:
    bool defer(std::size_t queued,unsigned frames,unsigned block,unsigned rate) noexcept {
        if(ready_)return false;
        if(block && waits_<2 && (held_+frames)*40<=rate &&
           queued<static_cast<std::uint64_t>(frames)+(block<=256?block:0)){
            ++waits_;held_+=frames;return true;
        }
        ready_=true;
        return false;
    }
};
// One deadline per block, bounded by real device demand in the producer.
// Preserve the original phase under normal wake jitter. After a stall never
// compress a whole run of overdue callbacks into a single scheduling quantum.
class CallbackPacing {
    std::uint64_t period_, next_{};
public:
    CallbackPacing(unsigned block, unsigned rate) noexcept
        : period_(rate ? (1000000000ULL*block+rate/2)/rate : 0) {}
    std::uint64_t delay(std::uint64_t now) const noexcept {
        return next_>now ? next_-now : 0;
    }
    void started(std::uint64_t now, bool low) noexcept {
        // A small recovery bias below the reserve threshold lets
        // the FIFO rebuild after starvation, without an immediate burst.
        const auto step=period_-(low ? period_/16 : 0);
        const auto ideal=next_ ? next_+step : now+step;
        next_=std::max(ideal,now+period_*3/4);
    }
};
}
