#pragma once
#include <cstdint>
namespace modern_asio {
enum class OutputPath { unavailable, native, shared_src };
constexpr OutputPath output_path(std::uint32_t session, std::uint32_t mix,
                                 unsigned channels) noexcept {
    if (!mix || channels < 2 || channels > 8) return OutputPath::unavailable;
    if (!session || session == mix) return OutputPath::native;
    if ((session == 44100 && mix == 48000) || (session == 48000 && mix == 44100))
        return OutputPath::shared_src;
    return OutputPath::unavailable;
}
} // namespace modern_asio
