#pragma once
#include <cstdint>
#include <cstddef>
namespace modern_asio {
constexpr unsigned session_block(unsigned requested) noexcept {
    switch (requested) {
    case 128: case 256: case 512: case 1024: return requested;
    default: return 512;
    }
}
// Preserve the default two blocks. Small ASIO blocks still need to cover
// one normal 10 ms shared-mode wake plus a producer block of headroom.
constexpr std::size_t session_target(unsigned block, unsigned rate, unsigned blocks) noexcept {
    const auto b = session_block(block);
    const std::size_t configured = b * (blocks == 1 ? 1u : 2u);
    const auto period = (static_cast<std::uint64_t>(rate) + 99) / 100;
    const auto minimum = ((period + b - 1) / b + (blocks == 1 ? 0u : 1u)) * b;
    if (minimum > 8u * b) return 8u * b;
    return configured < minimum ? static_cast<std::size_t>(minimum) : configured;
}
}
