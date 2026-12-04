#pragma once
#include "adb_win.hpp"
#include "gpu_bandwidth.hpp"
#include <filesystem>

namespace prefneko {
// One owned temporary directory per probe. No persistent device-side process.
class GpuBandwidthProbe {
public:
    GpuBandwidthProbe() = default;
    ~GpuBandwidthProbe();
    GpuBandwidthProbe(const GpuBandwidthProbe&) = delete;
    GpuBandwidthProbe& operator=(const GpuBandwidthProbe&) = delete;
    bool prepare(const std::string& serial, std::stop_token stop);
    std::optional<perf::GpuBandwidth> sample(std::stop_token stop);
    void reset();
    const std::string& error() const { return error_; }
private:
    Adb adb_;
    std::string serial_, remote_, error_;
};
std::filesystem::path gpuHelperPath();
}
