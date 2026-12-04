#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace perf {
struct ScreenSize {
    unsigned width{}, height{};
    bool operator==(const ScreenSize&) const = default;
};
struct DeviceInfo {
    std::string manufacturer, model, android, socVendor, soc, platform, abi, gpu;
    std::optional<unsigned> sdk, cpuCores;
    std::optional<std::uint64_t> memoryKiB; // /proc/meminfo MemTotal, not marketed RAM capacity.
    std::optional<ScreenSize> physicalSize, overrideSize;
    bool available() const;
};
DeviceInfo deviceInfo(std::string_view text);
std::string deviceGpuRenderer(std::string_view text);
} // namespace perf
