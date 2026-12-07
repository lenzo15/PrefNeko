#pragma once
#include "monitor.hpp"
#include "device_info_adb.hpp"
#include "device_store.hpp"

#include <map>
#include <memory>
#include <set>

namespace prefneko {
struct DeviceOverview {
    Device device;
    State state; // Only the latest sample; sampleCount counts all retained records.
    DeviceInfoState info;
    std::string alias;
    bool hidden{};
    const std::string& displayName() const { return alias.empty() ? device.model : alias; }
};
struct FleetState {
    std::vector<DeviceOverview> devices;
    State detail;
    std::string error, settingsError;
    std::size_t connected{}, sampling{}, pending{}, paused{};
    bool allPaused = true;
};

// Owns one independent, serial-pinned sampler per authorized device.
// New devices only discover connectivity until explicitly started.
// Selecting a detail view never reconfigures or resets any sampler.
class MonitorFleet {
public:
    explicit MonitorFleet(std::string selected = {}, std::optional<std::filesystem::path> settings = {});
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
    bool renameDevice(const std::string& serial, std::string alias);
    bool setHidden(const std::string& serial, bool hidden);
    bool forget(const std::string& serial); // Caller must confirm loss of this device's session.
    // Returns false without changing anything if any retained sample needs confirmation.
    bool close(bool discardSamples = false);
    // Empty serial exports all devices, including retained offline history.
    std::deque<Sample> samples(const std::string& serial = {}) const;
private:
    struct Entry {
        Device device;
        std::string alias;
        bool hidden{};
        std::unique_ptr<Monitor> monitor;
        std::unique_ptr<DeviceInfoProbe> info;
        bool paused = true; // Every newly discovered device waits for explicit Start.
        bool started{}; // Distinguishes not-yet-started from a paused session.
        bool gpuEnabled{}; // Only explicit per-device opt-in can set this.
    };
    void discover(std::stop_token stop);
    void chooseVisibleLocked();
    bool saveLocked(const std::string& omit = {});
    std::unique_ptr<DeviceStore> store_;
    std::string settingsError_;
    // Exclude forgotten serials until a successful list observes their absence.
    std::set<std::string> lastPresent_, suppressed_;
    mutable std::mutex mutex_;
    std::condition_variable_any changed_;
    std::map<std::string, Entry> entries_;
    std::string selected_, error_;
    unsigned generation_{};
    std::jthread discovery_;
};
} // namespace prefneko
