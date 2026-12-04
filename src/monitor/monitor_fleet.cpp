#include "monitor_fleet.hpp"
#include "adb_win.hpp"

#include <algorithm>
#include <iterator>
#include <set>
#include <tuple>

namespace prefneko {
using namespace std::chrono_literals;

MonitorFleet::MonitorFleet(std::string selected) : selected_(std::move(selected)) {
    discovery_ = std::jthread([this](std::stop_token stop) { discover(stop); });
}
MonitorFleet::~MonitorFleet() {
    discovery_.request_stop();
    changed_.notify_all();
    if (discovery_.joinable()) discovery_.join();
    // Cancel all workers before waiting for any one device's bounded cleanup.
    for (auto& [serial, entry] : entries_) {
        if (entry.monitor) entry.monitor->requestStop();
        if (entry.info) entry.info->requestStop();
    }
    entries_.clear();
}
void MonitorFleet::discover(std::stop_token stop) {
    while (!stop.stop_requested()) {
        unsigned generation;
        { std::lock_guard lock(mutex_); generation = generation_; }
        std::vector<Device> devices;
        std::string error;
        try {
            Adb adb; // Retry on F5 / reconnection even if adb was initially absent.
            const auto result = adb.run({"devices", "-l"}, stop);
            if (result.ok) devices = parseDevices(result.text);
            else error = "ADB 不可用";
        } catch (const std::exception& e) { error = e.what(); }
        if (stop.stop_requested()) return;
        std::unique_lock lock(mutex_);
        error_ = std::move(error);
        for (auto& [serial, entry] : entries_) entry.device.state = "offline";
        for (const auto& device : devices) {
            auto it = entries_.try_emplace(device.serial).first;
            auto& entry = it->second;
            entry.device = device;
            if (!entry.monitor && device.state == "device") {
                try {
                    entry.monitor = std::make_unique<Monitor>(device.serial, std::string{}, entry.paused);
                    if (entry.gpuEnabled) entry.monitor->enableGpuBandwidth(true);
                }
                catch (const std::exception& e) { error_ = e.what(); }
            }
            if (!entry.info && device.state == "device") {
                try { entry.info = std::make_unique<DeviceInfoProbe>(device.serial); }
                catch (const std::exception& e) { error_ = e.what(); }
            }
            if (selected_.empty() && device.state == "device") selected_ = device.serial;
        }
        for (auto& [serial, entry] : entries_) if (entry.info) entry.info->setOnline(entry.device.state == "device");
        changed_.wait_for(lock, stop, 2s, [&] { return generation != generation_; });
    }
}
FleetState MonitorFleet::state(bool includeSelectedHistory) const {
    std::lock_guard lock(mutex_);
    FleetState result;
    result.error = error_;
    result.detail.selected = selected_;
    result.detail.paused = true;
    result.detail.error = error_.empty() ? "等待设备连接" : error_;
    std::vector<Device> devices;
    for (const auto& [serial, entry] : entries_) {
        State snapshot;
        if (entry.monitor) snapshot = entry.monitor->state(serial == selected_ && includeSelectedHistory ? 3600 : 1);
        else {
            snapshot.selected = serial; snapshot.paused = entry.paused;
            snapshot.gpuBandwidthEnabled = entry.gpuEnabled;
        }
        snapshot.samplingStarted = entry.started;
        if (!entry.started && snapshot.gpuBandwidthEnabled) snapshot.gpuBandwidthStatus = "等待开始采样";
        if (entry.device.state != "device") {
            snapshot.online = false;
            snapshot.gpuBandwidth.reset();
            snapshot.gpuBandwidthStatus = !snapshot.gpuBandwidthEnabled ? "已关闭" : entry.device.state == "unauthorized" ? "等待设备授权" : "等待设备连接";
            snapshot.error = entry.device.state == "unauthorized" ? "请在设备上允许 USB 调试" : "设备离线，历史记录已保留";
        }
        if (entry.device.state == "device") {
            ++result.connected;
            if (!entry.started) ++result.pending;
            else if (snapshot.paused) ++result.paused;
            else if (snapshot.online) ++result.sampling;
        }
        if (serial == selected_) result.detail = snapshot;
        // Keep overview updates bounded regardless of number/length of sessions.
        if (snapshot.history.size() > 1) snapshot.history.erase(snapshot.history.begin(), snapshot.history.end() - 1);
        snapshot.devices.clear();
        devices.push_back(entry.device);
        result.devices.push_back({entry.device, std::move(snapshot), entry.info ? entry.info->state() : DeviceInfoState{}});
    }
    result.allPaused = result.connected == result.paused + result.pending;
    result.detail.devices = std::move(devices);
    return result;
}
void MonitorFleet::select(const std::string& serial) {
    std::lock_guard lock(mutex_);
    if (entries_.contains(serial)) selected_ = serial;
}
void MonitorFleet::pause(const std::string& serial, bool paused) {
    std::lock_guard lock(mutex_);
    const auto it = entries_.find(serial);
    if (it == entries_.end()) return;
    it->second.paused = paused;
    if (!paused) it->second.started = true;
    if (it->second.monitor) it->second.monitor->pause(paused);
}
void MonitorFleet::pauseAll(bool paused) {
    std::lock_guard lock(mutex_);
    // Applies to currently known devices only, never auto-starts future hotplug.
    for (auto& [serial, entry] : entries_) {
        entry.paused = paused;
        if (!paused) entry.started = true;
        if (entry.monitor) entry.monitor->pause(paused);
    }
}
void MonitorFleet::clear(const std::string& serial) {
    clearDevices({serial});
}
void MonitorFleet::clearDevices(const std::vector<std::string>& serials) {
    const std::set<std::string> targets(serials.begin(), serials.end());
    std::lock_guard lock(mutex_);
    for (const auto& serial : targets) {
        const auto it = entries_.find(serial);
        if (it != entries_.end() && it->second.monitor) it->second.monitor->clear();
    }
}
void MonitorFleet::enableGpuBandwidth(const std::string& serial, bool enabled) {
    std::lock_guard lock(mutex_);
    const auto it = entries_.find(serial);
    if (it == entries_.end()) return;
    it->second.gpuEnabled = enabled;
    if (it->second.monitor) it->second.monitor->enableGpuBandwidth(enabled);
}
void MonitorFleet::refresh() {
    {
        std::lock_guard lock(mutex_);
        ++generation_;
        for (auto& [serial, entry] : entries_) {
            if (entry.monitor) entry.monitor->refresh();
            if (entry.info) entry.info->refresh();
        }
    }
    changed_.notify_all();
}
std::deque<Sample> MonitorFleet::samples(const std::string& serial) const {
    std::deque<Sample> result;
    {
        std::lock_guard lock(mutex_);
        for (const auto& [key, entry] : entries_) if (entry.monitor && (serial.empty() || serial == key)) {
            auto state = entry.monitor->state();
            result.insert(result.end(), std::make_move_iterator(state.history.begin()), std::make_move_iterator(state.history.end()));
        }
    }
    std::stable_sort(result.begin(), result.end(), [](const Sample& a, const Sample& b) {
        return std::tie(a.time, a.serial) < std::tie(b.time, b.serial);
    });
    return result;
}
} // namespace prefneko
