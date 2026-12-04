#pragma once
#include "monitor.hpp"
#include "device_info_adb.hpp"

#include <map>
#include <memory>

namespace prefneko {
struct DeviceOverview {
    Device device;
    State state; // Only the latest sample; sampleCount counts all retained records.
    DeviceInfoState info;
};
struct FleetState {
    std::vector<DeviceOverview> devices;
    State detail;
    std::string error;
    std::size_t connected{}, sampling{}, pending{}, paused{};
    bool allPaused = true;
};

// Owns one independent, serial-pinned sampler per authorized device.
// New devices only discover connectivity until explicitly started.
// Selecting a detail view never reconfigures or resets any sampler.
class MonitorFleet {
public:
    explicit MonitorFleet(std::string selected = {});
    ~MonitorFleet();
    MonitorFleet(const MonitorFleet&) = delete;
    MonitorFleet& operator=(const MonitorFleet&) = delete;
    FleetState state(bool includeSelectedHistory = true) const;
    void select(const std::string& serial);
    void pause(const std::string& serial, bool paused);
    void pauseAll(bool paused);
    void clear(const std::string& serial);
    // Clears only this explicit, frozen set; never includes later hotplug devices.
    void clearDevices(const std::vector<std::string>& serials);
    void enableGpuBandwidth(const std::string& serial, bool enabled);
    void refresh();
    // Empty serial exports all devices, including retained offline history.
    std::deque<Sample> samples(const std::string& serial = {}) const;
private:
    struct Entry {
        Device device;
        std::unique_ptr<Monitor> monitor;
        std::unique_ptr<DeviceInfoProbe> info;
        bool paused = true; // Every newly discovered device waits for explicit Start.
        bool started{}; // Distinguishes not-yet-started from a paused session.
        bool gpuEnabled{}; // Only explicit per-device opt-in can set this.
    };
    void discover(std::stop_token stop);
    mutable std::mutex mutex_;
    std::condition_variable_any changed_;
    std::map<std::string, Entry> entries_;
    std::string selected_, error_;
    unsigned generation_{};
    std::jthread discovery_;
};
} // namespace prefneko
