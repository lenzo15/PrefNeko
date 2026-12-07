#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace gbif {
// Verified Gen7.3.0 Adreno 710 profile ONLY. These count data beats, not
// cycles, requests, utilization, GMEM size or all-device DDR traffic.
// Qualcomm KGSL: adreno-gpulist.h, adreno_get_bus_counters(), a6xx_reg.h.
constexpr std::uint32_t adreno710 = 0x07010000;
constexpr std::uint64_t bytesPerBeat = 32;
constexpr std::array<unsigned, 4> events{34, 35, 46, 47}; // AXI0/1 read, AXI0/1 write
using Beats = std::array<std::uint64_t, 4>;
struct Bytes { std::uint64_t read, write; };

inline std::optional<Bytes> intervalBytes(const Beats& before, const Beats& after) {
    std::array<std::uint64_t, 2> sums{};
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (after[i] < before[i]) return {}; // reset; do not infer a wrap
        const auto delta = after[i] - before[i];
        auto& sum = sums[i / 2];
        if (delta > std::numeric_limits<std::uint64_t>::max() / bytesPerBeat - sum) return {};
        sum += delta;
    }
    return Bytes{sums[0] * bytesPerBeat, sums[1] * bytesPerBeat};
}
}  // namespace gbif
