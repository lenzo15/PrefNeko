#include "monitor.hpp"
#include "adb_win.hpp"
#include "gpu_bandwidth_adb.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace prefneko {
using namespace std::chrono_literals;
namespace {
std::map<std::string, std::string> sections(const std::string& text) {
    std::map<std::string, std::string> result;
    std::string* current = nullptr;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (line.ends_with('\r')) line.pop_back();
        if (line.starts_with("@@GP:")) current = &result[line.substr(5)];
        else if (current) { *current += line; *current += '\n'; }
    }
    return result;
}
std::string healthCommand(const std::string& package, bool sensors) {
    std::string cmd = R"(printf '\n@@GP:cpu\n';
hz=$(getconf CLK_TCK 2>/dev/null); printf 'HZ %s\n' "$hz";
read -r up unused </proc/uptime; printf 'UP %s\n' "$up";
head -n 1 /proc/stat;)";
    if (!package.empty()) {
        const auto p = perf::shellQuote(package);
        cmd += "\napp=" + p + R"(;
ps -A -o PID,NAME | while read -r pid name; do
    case "$name" in
        "$app"|"$app":*)
            if read -r line 2>/dev/null <"/proc/$pid/stat"; then printf 'PROC %s\n' "$line"; fi;;
    esac;
done;)";
        if (sensors) {
            cmd += R"(
printf '\n@@GP:proc_mem\n';
ps -A -o PID,NAME | while read -r pid name; do
    case "$name" in
        "$app"|"$app":*)
            printf 'PROC_MEMORY %s\n' "$pid";
            grep -E '^(VmSize|VmSwap):' "/proc/$pid/status" 2>/dev/null;;
    esac;
done;)";
            cmd += "\nprintf '\\n@@GP:mem\\n'; dumpsys meminfo " + p + ';';
        }
    }
    if (sensors) cmd += R"(
printf '\n@@GP:bat\n'; dumpsys battery;
printf '\n@@GP:thermal\n'; dumpsys thermalservice;
printf '\n@@GP:zones\n';
for z in /sys/class/thermal/thermal_zone*; do
    if [ -r "$z/type" ] && [ -r "$z/temp" ] && read -r name <"$z/type"; then
        case "$name" in
            *cpu*|*gpu*|*skin*|*shell*|*CPU*|*GPU*|*SKIN*|*SHELL*)
                if read -r value 2>/dev/null <"$z/temp"; then printf '%s %s\n' "$name" "$value"; fi;;
        esac;
    fi;
done;)";
    return cmd + "\ntrue";
}
std::string csvString(std::string value) {
    // Prevent spreadsheet formula interpretation of externally supplied labels.
    if (!value.empty() && (value[0] == '=' || value[0] == '+' || value[0] == '-' || value[0] == '@')) value.insert(0, "'");
    std::string out = "\"";
    for (char c : value) { if (c == '"') out += '"'; out += c; }
    return out + '"';
}
}

std::vector<Device> parseDevices(std::string_view dump) {
    std::vector<Device> result;
    std::istringstream in{std::string(dump)};
    for (std::string line; std::getline(in, line);) {
        Device d;
        std::istringstream fields(line);
        if (!(fields >> d.serial >> d.state) || (d.state != "device" && d.state != "offline" && d.state != "unauthorized")) continue;
        for (std::string field; fields >> field;) if (field.starts_with("model:")) d.model = field.substr(6);
        if (d.model.empty()) d.model = d.serial;
        else std::replace(d.model.begin(), d.model.end(), '_', ' ');
        result.push_back(std::move(d));
    }
    return result;
}

void exportCsv(const std::filesystem::path& path, const std::deque<Sample>& samples) {
    std::ofstream out(path, std::ios::binary);
    if (!out) throw std::runtime_error("Cannot create the CSV file.");
    out << "\xEF\xBB\xBFtimestamp,device,package,interval_s,fps,display_hz,frames,jank_10min,bigjank_10min,max_gap_ms,cpu_app_pct_of_device,cpu_device_pct,pss_mib,memory_peak_mib,rss_mib,virtual_memory_mib,swap_memory_mib,battery_pct,battery_c,cpu_c,gpu_c,skin_c,thermal_status,gpu_external_read_gb_s,gpu_external_write_gb_s,gpu_bandwidth_window_s\r\n";
    out << std::fixed << std::setprecision(3);
    const auto field = [&out](std::optional<double> v) { out << ','; if (v) out << *v; };
    for (const auto& s : samples) {
        const auto t = std::chrono::system_clock::to_time_t(s.time);
        std::tm local{};
        localtime_s(&local, &t);
        out << std::put_time(&local, "%Y-%m-%d %H:%M:%S") << ',' << csvString(s.serial) << ',' << csvString(s.package) << ',' << s.interval;
        field(s.fps); field(s.hz);
        out << ',';
        if (s.fps) out << s.frames.frames;
        if (s.jank10min) out << ',' << s.jank10min->jank << ',' << s.jank10min->bigJank;
        else out << ",,";
        field(s.frames.gaps ? std::optional(s.frames.worst / 1e6) : std::nullopt);
        field(s.health.cpu.app); field(s.health.cpu.device);
        field(s.health.memory.pss ? std::optional(*s.health.memory.pss / 1024.0) : std::nullopt);
        field(s.memoryPeakPss ? std::optional(*s.memoryPeakPss / 1024.0) : std::nullopt);
        field(s.health.memory.rss ? std::optional(*s.health.memory.rss / 1024.0) : std::nullopt);
        field(s.health.memory.virtualSize ? std::optional(*s.health.memory.virtualSize / 1024.0) : std::nullopt);
        field(s.health.memory.swap ? std::optional(*s.health.memory.swap / 1024.0) : std::nullopt);
        field(s.health.battery.level); field(s.health.battery.celsius);
        field(s.health.thermal.cpu); field(s.health.thermal.gpu); field(s.health.thermal.skin);
        field(s.health.thermal.status ? std::optional<double>(*s.health.thermal.status) : std::nullopt);
        field(s.gpuBandwidth ? std::optional(s.gpuBandwidth->readGBs) : std::nullopt);
        field(s.gpuBandwidth ? std::optional(s.gpuBandwidth->writeGBs) : std::nullopt);
        field(s.gpuBandwidth ? std::optional(s.gpuBandwidth->interval) : std::nullopt);
        out << "\r\n";
    }
    out.flush();
    if (!out) throw std::runtime_error("Cannot finish writing the CSV file.");
}

Monitor::Monitor(std::string serial, std::string package, bool initiallyPaused) : filter_(std::move(package)) {
    state_.selected = std::move(serial);
    state_.paused = initiallyPaused;
    sampler_ = std::jthread([this](std::stop_token stop) { run(stop); });
    healthWorker_ = std::jthread([this](std::stop_token stop) { healthLoop(stop); });
    gpuWorker_ = std::jthread([this](std::stop_token stop) { gpuLoop(stop); });
}
void Monitor::requestStop() {
    sampler_.request_stop();
    healthWorker_.request_stop();
    gpuWorker_.request_stop();
    changed_.notify_all();
}
Monitor::~Monitor() {
    requestStop();
    if (sampler_.joinable()) sampler_.join();
    if (healthWorker_.joinable()) healthWorker_.join();
    if (gpuWorker_.joinable()) gpuWorker_.join();
}
State Monitor::state(std::size_t historyLimit) const {
    std::lock_guard lock(mutex_);
    State snapshot;
    snapshot.devices = state_.devices;
    snapshot.selected = state_.selected; snapshot.package = state_.package;
    snapshot.layer = state_.layer; snapshot.error = state_.error;
    snapshot.paused = state_.paused; snapshot.online = state_.online;
    snapshot.gpuBandwidthEnabled = state_.gpuBandwidthEnabled;
    snapshot.gpuBandwidth = state_.gpuBandwidth; snapshot.gpuBandwidthStatus = state_.gpuBandwidthStatus;
    snapshot.revision = state_.revision; snapshot.session = state_.session;
    snapshot.memoryPeak = state_.memoryPeak; snapshot.averages = state_.averages;
    snapshot.sampleCount = state_.history.size();
    const auto count = std::min(historyLimit, snapshot.sampleCount);
    snapshot.history.assign(state_.history.end() - static_cast<std::ptrdiff_t>(count), state_.history.end());
    if (snapshot.gpuBandwidth && Clock::now() - gpuTime_ > 4s) {
        snapshot.gpuBandwidth.reset();
        snapshot.gpuBandwidthStatus = "等待新的 GPU 带宽采样";
    }
    return snapshot;
}
void Monitor::resetGpuLocked() {
    ++gpuVersion_;
    state_.gpuBandwidth.reset(); gpuTime_ = {};
    state_.gpuBandwidthStatus = !state_.gpuBandwidthEnabled ? "已关闭" : state_.paused ? "已暂停" : "等待采样";
}
void Monitor::enableGpuBandwidth(bool enabled) {
    {
        std::lock_guard lock(mutex_);
        if (enabled == state_.gpuBandwidthEnabled) return;
        state_.gpuBandwidthEnabled = enabled;
        resetGpuLocked(); ++state_.revision;
    }
    changed_.notify_all();
}
void Monitor::select(std::string serial) {
    {
        std::lock_guard lock(mutex_);
        if (serial == state_.selected) return;
        state_.selected = std::move(serial);
        state_.history.clear();
        state_.package.clear(); state_.layer.clear(); state_.error.clear();
        state_.online = false;
        activeSerial_.clear(); health_ = {}; healthTime_ = {}; state_.memoryPeak = {}; state_.averages = {};
        ++state_.session; ++state_.revision; ++generation_; ++contextVersion_;
        resetGpuLocked();
    }
    changed_.notify_all();
}
void Monitor::pause(bool paused) {
    {
        std::lock_guard lock(mutex_);
        if (state_.paused == paused) return;
        state_.paused = paused;
        resetGpuLocked();
        ++generation_; ++contextVersion_; ++state_.revision;
        health_ = {};
    }
    changed_.notify_all();
}
void Monitor::clear() {
    {
        std::lock_guard lock(mutex_);
        state_.history.clear(); state_.memoryPeak = {}; state_.averages = {};
        health_ = {}; healthTime_ = {};
        // Reject a sensor read started before Clear; reacquire memory for the new session.
        ++contextVersion_; ++state_.session; ++state_.revision; ++generation_;
        resetGpuLocked();
    }
    changed_.notify_all();
}
void Monitor::refresh() {
    { std::lock_guard lock(mutex_); ++generation_; resetGpuLocked(); ++state_.revision; }
    changed_.notify_all();
}
bool Monitor::wait(std::stop_token stop, Clock::time_point deadline, unsigned generation) {
    std::unique_lock lock(mutex_);
    return changed_.wait_until(lock, stop, deadline, [&] { return generation_ != generation; });
}
void Monitor::updateContext(const std::string& serial, const perf::Foreground& target, bool online) {
    // Caller holds mutex_. Layer-only changes reset FPS, not process metrics.
    if (serial != activeSerial_ || state_.package != target.package || state_.online != online) {
        activeSerial_ = serial; state_.package = target.package; state_.online = online;
        health_ = {}; healthTime_ = {}; state_.memoryPeak = {}; state_.averages = {}; ++contextVersion_;
        resetGpuLocked();
        changed_.notify_all();
    }
    state_.layer = target.layer;
}
void Monitor::run(std::stop_token stop) {
    try {
        Adb adb;
        auto nextDiscovery = Clock::time_point::min(), nextReport = Clock::now() + 1s;
        auto windowStart = Clock::now();
        perf::Frames frames;
        perf::JankWindow janks;
        std::optional<perf::Tick> jankClock;
        auto jankHost = Clock::now();
        const auto resetJanks = [&] { janks = {}; jankClock.reset(); jankHost = Clock::now(); };
        const auto advanceJankClock = [&](Clock::time_point now, perf::Tick latestPresent = 0) {
            // Preserve device presentation timestamps. Host monotonic time lets
            // old events expire even when the app stops submitting frames.
            if (jankClock) {
                *jankClock += std::chrono::duration_cast<std::chrono::nanoseconds>(now - jankHost).count();
                *jankClock = std::max(*jankClock, latestPresent);
            } else if (latestPresent > 0) jankClock = latestPresent;
            jankHost = now;
        };
        std::optional<double> hz;
        unsigned seenGeneration = 0;
        unsigned long long seenSession = 0;
        std::string serial, layer, package;
        while (!stop.stop_requested()) {
            const auto loopStart = Clock::now();
            unsigned gen;
            unsigned long long session;
            bool paused;
            std::string selected;
            {
                std::lock_guard lock(mutex_);
                gen = generation_; paused = state_.paused; selected = state_.selected; session = state_.session;
            }
            if (session != seenSession) { resetJanks(); seenSession = session; }
            if (gen != seenGeneration) {
                frames = {}; hz.reset(); windowStart = Clock::now(); nextDiscovery = Clock::time_point::min();
                seenGeneration = gen;
            }
            if (Clock::now() >= nextDiscovery) {
                auto devicesResult = adb.run({"devices", "-l"}, stop);
                auto devices = parseDevices(devicesResult.text);
                std::string nextSerial;
                if (!selected.empty()) {
                    for (const auto& d : devices) if (d.serial == selected && d.state == "device") nextSerial = d.serial;
                } else {
                    for (const auto& d : devices) if (d.state == "device") { nextSerial = d.serial; break; }
                }
                perf::Foreground target;
                std::string error;
                if (!devicesResult.ok) error = "ADB 不可用";
                else if (nextSerial.empty()) error = selected.empty() ? "等待设备连接" : "设备离线或未授权";
                else if (!paused) {
                    auto dump = adb.shell(nextSerial, "(dumpsys window displays | grep -F mCurrentFocus || "
                                                     "dumpsys window | grep -F mCurrentFocus); dumpsys SurfaceFlinger --list", stop);
                    if (!dump.ok) { nextSerial.clear(); error = "连接中断"; }
                    else {
                        target = perf::foreground(dump.text);
                        if (!filter_.empty() && target.package != filter_) target = {};
                        if (target.package.empty()) error = "等待前台应用";
                    }
                }
                std::lock_guard lock(mutex_);
                if (generation_ != gen) continue;
                state_.devices = std::move(devices);
                if (state_.selected.empty() && !nextSerial.empty()) state_.selected = nextSerial;
                if (paused && nextSerial == serial) target = {state_.package, state_.layer};
                if (serial != nextSerial || package != target.package) resetJanks();
                if (serial != nextSerial || layer != target.layer || package != target.package) {
                    frames = {}; hz.reset(); windowStart = Clock::now();
                }
                serial = nextSerial; package = target.package; layer = target.layer;
                updateContext(serial, target, !serial.empty());
                state_.error = std::move(error); ++state_.revision;
                nextDiscovery = Clock::now() + 2s;
            }
            if (!paused && !serial.empty() && !layer.empty()) {
                auto result = adb.shell(serial, "dumpsys SurfaceFlinger --latency " + perf::shellQuote(layer), stop);
                auto sample = result.ok ? perf::latency(result.text) : perf::Latency{};
                std::lock_guard lock(mutex_);
                if (gen != generation_) continue;
                if (sample.period > 0) {
                    hz = 1e9 / sample.period;
                    const bool had = frames.available();
                    if (had && !sample.presents.empty() && sample.presents.back() < frames.latestPresent()) resetJanks();
                    const bool continuous = frames.ingest(sample);
                    const auto captured = Clock::now();
                    advanceJankClock(captured, frames.latestPresent());
                    for (const auto& event : frames.takeJanks()) janks.add(event.present, event.big);
                    if (!continuous || (!had && frames.available())) windowStart = captured;
                } else { frames = {}; hz.reset(); windowStart = Clock::now(); }
            }
            const auto now = Clock::now();
            if (!paused && now >= nextReport) {
                Sample sample;
                sample.time = std::chrono::system_clock::now(); sample.monotonic = now;
                sample.serial = serial; sample.package = package;
                sample.interval = std::chrono::duration<double>(now - windowStart).count();
                sample.hz = hz;
                sample.frames = frames.take();
                // A period or a replayed ring buffer is not a new observation of presented FPS.
                if (sample.frames.frames > 0 && sample.interval >= 0.5) sample.fps = sample.frames.frames / sample.interval;
                advanceJankClock(now);
                if (jankClock) {
                    const auto counts = janks.counts(*jankClock);
                    if (sample.fps && frames.jankReady()) sample.jank10min = counts;
                }
                std::lock_guard lock(mutex_);
                if (!stop.stop_requested() && gen == generation_ && !serial.empty()) {
                    if (now - healthTime_ < 8s) sample.health = health_;
                    sample.memoryPeakPss = state_.memoryPeak.pss;
                    if (state_.gpuBandwidthEnabled && now - gpuTime_ < 4s) sample.gpuBandwidth = state_.gpuBandwidth;
                    if (sample.fps) state_.averages.fps.add(*sample.fps, sample.interval);
                    state_.history.push_back(std::move(sample));
                    if (state_.history.size() > 3600) state_.history.pop_front();
                    ++state_.revision;
                }
                nextReport = now + 1s; windowStart = now;
            }
            wait(stop, loopStart + (paused || serial.empty() ? 500ms : 300ms), gen);
        }
    } catch (const std::exception& e) {
        std::lock_guard lock(mutex_); state_.error = e.what(); state_.online = false; ++state_.revision;
    }
}

void Monitor::healthLoop(std::stop_token stop) {
    try {
        Adb adb;
        unsigned seenContext = 0;
        perf::CpuSnapshot previousCpu;
        auto nextSensors = Clock::time_point::min();
        while (!stop.stop_requested()) {
            std::string serial, package;
            unsigned context;
            {
                std::unique_lock lock(mutex_);
                changed_.wait(lock, stop, [&] { return !activeSerial_.empty() && !state_.paused; });
                if (stop.stop_requested()) break;
                serial = activeSerial_; package = state_.package; context = contextVersion_;
                if (context != seenContext) {
                    seenContext = context; previousCpu = {}; nextSensors = Clock::time_point::min();
                }
            }
            const auto start = Clock::now();
            const bool sensors = start >= nextSensors;
            const auto result = adb.shell(serial, healthCommand(package, sensors), stop);
            if (result.ok) {
                const auto parts = sections(result.text);
                auto get = [&parts](const char* key) -> std::string_view {
                    const auto it = parts.find(key);
                    return it == parts.end() ? std::string_view{} : std::string_view(it->second);
                };
                auto nowCpu = perf::cpu(get("cpu"));
                Health update;
                update.cpu = perf::cpuBetween(previousCpu, nowCpu);
                const double cpuWeight = static_cast<double>(nowCpu.total - previousCpu.total);
                previousCpu = std::move(nowCpu);
                if (sensors) {
                    update.memory = perf::memory(get("mem"), get("proc_mem")); update.battery = perf::battery(get("bat"));
                    update.thermal = perf::thermal(get("thermal"), get("zones")); nextSensors = start + 5s;
                }
                std::lock_guard lock(mutex_);
                if (context == contextVersion_) {
                    health_.cpu = update.cpu;
                    if (update.cpu.app) state_.averages.cpu.add(*update.cpu.app, cpuWeight);
                    if (sensors) {
                        state_.memoryPeak.observe(update.memory);
                        if (update.memory.pss) state_.averages.pss.add(*update.memory.pss / 1024.0);
                        health_ = std::move(update);
                    }
                    healthTime_ = Clock::now();
                }
            } else {
                previousCpu = {}; nextSensors = Clock::time_point::min();
                std::lock_guard lock(mutex_);
                if (context == contextVersion_) health_ = {};
            }
            std::unique_lock lock(mutex_);
            changed_.wait_until(lock, stop, start + 1500ms, [&] { return contextVersion_ != context; });
        }
    } catch (...) { /* Main sampler publishes ADB startup failures. */ }
}
void Monitor::gpuLoop(std::stop_token stop) {
    std::unique_ptr<GpuBandwidthProbe> probe;
    unsigned preparedVersion = 0;
    std::optional<unsigned> failedVersion;
    while (!stop.stop_requested()) {
        unsigned version;
        std::string serial;
        {
            std::unique_lock lock(mutex_);
            version = gpuVersion_;
            const bool active = state_.gpuBandwidthEnabled && !state_.paused && state_.online && !activeSerial_.empty();
            if (!active || failedVersion == version) {
                lock.unlock();
                probe.reset(); // Never hold the state/UI lock while invoking ADB.
                lock.lock();
                changed_.wait(lock, stop, [&] { return gpuVersion_ != version; });
                continue;
            }
            serial = activeSerial_;
        }
        const auto start = Clock::now();
        try {
            if (!probe || preparedVersion != version) {
                probe.reset();
                probe = std::make_unique<GpuBandwidthProbe>();
                if (!probe->prepare(serial, stop)) {
                    std::lock_guard lock(mutex_);
                    if (gpuVersion_ == version) {
                        state_.gpuBandwidth.reset(); state_.gpuBandwidthStatus = probe->error();
                        ++state_.revision; failedVersion = version;
                    }
                    continue;
                }
                preparedVersion = version;
            }
            {
                std::lock_guard lock(mutex_);
                if (gpuVersion_ != version || stop.stop_requested()) continue;
            }
            const auto value = probe->sample(stop);
            {
                std::lock_guard lock(mutex_);
                if (gpuVersion_ != version || stop.stop_requested()) continue;
                state_.gpuBandwidth = value;
                gpuTime_ = Clock::now();
                state_.gpuBandwidthStatus = value ? "采集中 · 整机 GPU 外部带宽" : probe->error();
                if (!value && !probe->windowGap()) failedVersion = version; // No silent retry loop on unsupported drivers.
                ++state_.revision;
            }
        } catch (const std::exception& e) {
            std::lock_guard lock(mutex_);
            if (gpuVersion_ == version) {
                state_.gpuBandwidth.reset();
                state_.gpuBandwidthStatus = std::string("GPU 采集失败：") + e.what();
                failedVersion = version; ++state_.revision;
            }
        }
        std::unique_lock lock(mutex_);
        changed_.wait_until(lock, stop, start + 1200ms, [&] { return gpuVersion_ != version; });
    }
    // Probe is RAII-owned; removing its private temp directory cannot affect other profilers.
}
}  // namespace prefneko
