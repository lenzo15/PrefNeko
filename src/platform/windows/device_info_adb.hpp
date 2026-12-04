#pragma once
#include "device_info.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace prefneko {
struct DeviceInfoState {
    perf::DeviceInfo data;
    bool loading{}, queried{};
    std::string error;
};

// One read-only, serial-pinned cache per device, independent of performance sampling.
// Reads on connection or explicit refresh only. Never probes/deploys GPU counters.
class DeviceInfoProbe {
public:
    explicit DeviceInfoProbe(std::string serial);
    ~DeviceInfoProbe();
    DeviceInfoProbe(const DeviceInfoProbe&)=delete;
    DeviceInfoProbe& operator=(const DeviceInfoProbe&)=delete;
    DeviceInfoState state() const;
    void setOnline(bool online);
    void refresh();
    void requestStop();
private:
    void run(std::stop_token stop);
    const std::string serial_;
    mutable std::mutex mutex_;
    std::condition_variable_any changed_;
    DeviceInfoState state_;
    bool online_{};
    unsigned generation_{};
    std::jthread worker_;
};
} // namespace prefneko
