#pragma once
#include <algorithm>
#include <cstdint>
namespace modern_asio {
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
        // A small recovery bias when less than one block is queued lets
        // the FIFO rebuild after starvation, without an immediate burst.
        const auto step=period_-(low ? period_/16 : 0);
        const auto ideal=next_ ? next_+step : now+step;
        next_=std::max(ideal,now+period_*3/4);
    }
};
}
