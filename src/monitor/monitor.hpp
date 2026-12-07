#pragma once
#include "metrics.hpp"
#include "gpu_bandwidth.hpp"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace prefneko {
using Clock = std::chrono::steady_clock;
struct Device {
    std::string serial, model, state;
};
struct Health {
    perf::Cpu cpu;
    perf::Memory memory;
    perf::Battery battery;
    perf::Thermal thermal;
};
struct Sample {
    std::chrono::system_clock::time_point time;
    Clock::time_point monotonic;
    std::string serial, package;
    std::optional<double> fps, hz;
    perf::FrameWindow frames;
    std::optional<perf::JankCounts> jank10min;
    Health health;
    std::optional<perf::GpuBandwidth> gpuBandwidth;
    std::optional<perf::Tick> memoryPeakPss;  // Session peak at this sample, KiB.
    double interval{};
};
struct Averages {
    perf::Average fps;     // Weighted by valid frame observation time.
    perf::Average cpu;     // Weighted by all-core CPU time, still 0-100%.
    perf::Average pss;     // MiB, one observation per fresh memory read.
};
struct State {
    std::vector<Device> devices;
    std::string selected, package, layer, error;
    bool paused{}, online{};
    bool samplingStarted{}; // Desktop fleet metadata: an explicit Start has occurred.
    bool gpuBandwidthEnabled{}; // Opt-in for each application launch; never persisted.
    std::optional<perf::GpuBandwidth> gpuBandwidth;
    std::string gpuBandwidthStatus = "已关闭";
    unsigned long long revision{}, session{};
    std::deque<Sample> history;
    std::size_t sampleCount{}; // Total retained samples, including in lightweight snapshots.
    perf::MemoryPeak memoryPeak;
    Averages averages;
};
std::vector<Device> parseDevices(std::string_view dump);
void exportCsv(const std::filesystem::path& path, const std::deque<Sample>& samples);

class Monitor {
public:
    explicit Monitor(std::string serial = {}, std::string package = {}, bool initiallyPaused = false);
    ~Monitor();
    Monitor(const Monitor&) = delete;
    Monitor& operator=(const Monitor&) = delete;
    State state(std::size_t historyLimit = 3600) const;
    void requestStop();
    void select(std::string serial);
    void pause(bool paused);
    void clear();
    void refresh();
    void enableGpuBandwidth(bool enabled);
private:
    // Exit must inspect all histories atomically with respect to sampler commits.
    friend class MonitorFleet;
    void run(std::stop_token stop);
    void healthLoop(std::stop_token stop);
    void gpuLoop(std::stop_token stop);
    void resetGpuLocked();
    void updateContext(const std::string& serial, const perf::Foreground& target, bool online);
    bool wait(std::stop_token stop, Clock::time_point deadline, unsigned generation);
    mutable std::mutex mutex_;
    std::condition_variable_any changed_;
    State state_;
    std::string filter_, activeSerial_;
    unsigned generation_{}, contextVersion_{};
    Health health_;
    Clock::time_point healthTime_{};
    unsigned gpuVersion_{};
    Clock::time_point gpuTime_{};
    std::jthread sampler_, healthWorker_, gpuWorker_;
};
}  // namespace prefneko
