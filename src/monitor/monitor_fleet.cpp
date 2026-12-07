#include "monitor_fleet.hpp"
#include "adb_win.hpp"

#include <algorithm>
#include <iterator>
#include <set>
#include <tuple>
#include <utility>

namespace prefneko {
using namespace std::chrono_literals;

MonitorFleet::MonitorFleet(std::string selected, std::optional<std::filesystem::path> settings)
    : selected_(std::move(selected)) {
    if (settings) {
        store_ = std::make_unique<DeviceStore>(*settings);
        for (auto& d : store_->load()) {
            auto& entry = entries_[d.serial];
            entry.device = {d.serial, std::move(d.model), "offline"};
            entry.alias = std::move(d.alias); entry.hidden = d.hidden;
        }
        settingsError_ = store_->readOnlyReason();
        // A stored hidden device must never become the initial detail view.
        if (entries_.contains(selected_) && entries_.at(selected_).hidden) chooseVisibleLocked();
    }
    discovery_ = std::jthread([this](std::stop_token stop) { discover(stop); });
}
MonitorFleet::~MonitorFleet() { close(true); }

bool MonitorFleet::close(bool discardSamples) {
    {
        std::lock_guard fleetLock(mutex_);
        // Fence *all* sample commits, not just discovery or the last UI snapshot.
        // Keep the locks until stop is requested; otherwise a first sample could
        // land between an empty check and teardown. A declined check changes nothing.
        std::vector<std::unique_lock<std::mutex>> locks;
        for (auto& [_, e] : entries_) if (e.monitor) {
            locks.emplace_back(e.monitor->mutex_);
            if (!discardSamples && !e.monitor->state_.history.empty()) return false;
        }
        discovery_.request_stop();
        for (auto& [_, e] : entries_) {
            if (e.monitor) e.monitor->requestStop();
            if (e.info) e.info->requestStop();
        }
    }
    changed_.notify_all();
    if (discovery_.joinable()) discovery_.join();
    decltype(entries_) retired;
    { std::lock_guard lock(mutex_); entries_.swap(retired); selected_.clear(); }
    return true; // Worker destructors join and drop in-memory histories.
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
        if (stop.stop_requested()) return;
        if (generation != generation_) continue; // Stale result from before a refresh/deletion.
        if (error.empty()) {
            lastPresent_.clear();
            for (const auto& device : devices) lastPresent_.insert(device.serial);
            std::erase_if(suppressed_, [&](const auto& serial){ return !lastPresent_.contains(serial); });
        }
        error_ = std::move(error);
        bool dirty = false;
        for (auto& [serial, entry] : entries_) entry.device.state = "offline";
        for (const auto& device : devices) {
            if (suppressed_.contains(device.serial)) continue;
            auto [it, added] = entries_.try_emplace(device.serial);
            auto& entry = it->second;
            // Offline/unauthorized rows often omit model. Keep the last actual model.
            if (added || (device.model != device.serial && device.model != entry.device.model)) {
                entry.device = device; dirty = true;
            } else entry.device.state = device.state;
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
        }
        chooseVisibleLocked();
        if (dirty) saveLocked();
        for (auto& [serial, entry] : entries_) if (entry.info) entry.info->setOnline(entry.device.state == "device");
        changed_.wait_for(lock, stop, 2s, [&] { return generation != generation_; });
    }
}
FleetState MonitorFleet::state(bool includeSelectedHistory) const {
    std::lock_guard lock(mutex_);
    FleetState result;
    result.error = error_;
    result.settingsError = settingsError_;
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
        if (!entry.hidden) devices.push_back(entry.device);
        result.devices.push_back({entry.device, std::move(snapshot), entry.info ? entry.info->state() : DeviceInfoState{},
                                  entry.alias, entry.hidden});
    }
    result.allPaused = result.connected == result.paused + result.pending;
    result.detail.devices = std::move(devices);
    return result;
}
void MonitorFleet::chooseVisibleLocked() {
    auto it = entries_.find(selected_);
    // Keep an explicit --serial target that has not connected yet.
    if (!selected_.empty() && (it == entries_.end() || !it->second.hidden)) return;
    selected_.clear();
    for (const auto& [serial, e] : entries_) if (!e.hidden) {
        if (selected_.empty()) selected_ = serial;
        if (e.device.state == "device") { selected_ = serial; break; }
    }
}
bool MonitorFleet::saveLocked(const std::string& omit) {
    if (!store_) return true;
    try {
        std::vector<SavedDevice> rows;
        for (const auto& [serial, e] : entries_) if (serial != omit)
            rows.push_back({serial, e.device.model, e.alias, e.hidden});
        store_->save(rows); settingsError_.clear(); return true;
    } catch (const std::exception& e) { settingsError_ = e.what(); return false; }
}
bool MonitorFleet::renameDevice(const std::string& serial, std::string alias) {
    std::lock_guard lock(mutex_);
    auto it = entries_.find(serial);
    if (it == entries_.end()) return false;
    it->second.alias.swap(alias);
    if (saveLocked()) return true;
    it->second.alias.swap(alias); return false;
}
bool MonitorFleet::setHidden(const std::string& serial, bool hidden) {
    std::lock_guard lock(mutex_);
    auto it = entries_.find(serial);
    if (it == entries_.end()) return false;
    auto previous = std::exchange(it->second.hidden, hidden);
    if (!saveLocked()) { it->second.hidden = previous; return false; }
    chooseVisibleLocked(); return true;
}
bool MonitorFleet::forget(const std::string& serial) {
    Entry retired;
    {
        std::lock_guard lock(mutex_);
        auto it = entries_.find(serial);
        if (it == entries_.end() || !saveLocked(serial)) return false;
        // Even a failed ADB list (all rows temporarily marked offline) must not undo deletion.
        // An absent row from the last successful list is already disconnected.
        if (lastPresent_.contains(serial)) suppressed_.insert(serial);
        ++generation_;
        retired = std::move(it->second); entries_.erase(it);
        if (serial == selected_) selected_.clear();
        if (retired.monitor) retired.monitor->requestStop();
        if (retired.info) retired.info->requestStop();
        chooseVisibleLocked();
    }
    changed_.notify_all(); return true;
}
void MonitorFleet::select(const std::string& serial) {
    std::lock_guard lock(mutex_);
    if (auto it = entries_.find(serial); it != entries_.end() && !it->second.hidden) selected_ = serial;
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
        if (!settingsError_.empty() && store_ && store_->readOnlyReason().empty()) saveLocked();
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
