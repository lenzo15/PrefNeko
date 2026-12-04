#include "gpu_bandwidth.hpp"
#include <cmath>
#include <cstdint>
#include <locale>
#include <sstream>
#include <string>

namespace perf {
std::optional<GpuBandwidth> gpuBandwidth(std::string_view text) {
    std::istringstream in{std::string(text)};
    in.imbue(std::locale::classic());
    std::string tag, extra;
    double seconds{}, readBytes{}, writeBytes{};
    unsigned bits{};
    std::uint64_t gpuId{};
    if (!(in >> tag >> seconds >> readBytes >> writeBytes >> bits >> gpuId) ||
        tag != "GPUBW1" || (in >> extra)) return {};
    if (!std::isfinite(seconds) || seconds < 0.5 || seconds > 4 ||
        !std::isfinite(readBytes) || !std::isfinite(writeBytes) ||
        readBytes < 0 || writeBytes < 0 || !gpuId || gpuId > 0xFFFFFFFFULL ||
        bits < 8 || bits > 4096 || (bits & (bits - 1))) return {};
    const auto rd = readBytes / seconds / 1e9, wr = writeBytes / seconds / 1e9;
    if (!std::isfinite(rd) || !std::isfinite(wr)) return {};
    return GpuBandwidth{rd, wr, seconds, bits};
}
}
