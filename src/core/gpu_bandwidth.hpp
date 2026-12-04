#pragma once
#include <optional>
#include <string_view>

namespace perf {
struct GpuBandwidth {
    double readGBs{}, writeGBs{}, interval{}; // Decimal GB/s; whole GPU, external bus.
    unsigned busBits{};
};
std::optional<GpuBandwidth> gpuBandwidth(std::string_view text);
}
