#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace perf {
using Tick = std::int64_t;

struct Foreground {
    std::string package, layer;
    bool operator==(const Foreground&) const = default;
};
Foreground foreground(std::string_view dump);
std::string shellQuote(std::string_view text);

struct Latency {
    Tick period{};
    std::vector<Tick> presents;
};
Latency latency(std::string_view dump);
struct FrameWindow {
    std::size_t frames{}, gaps{};
    Tick worst{};
};
struct JankEvent { Tick present; bool big; };
struct JankCounts { std::size_t jank{}, bigJank{}; };
// Event timestamps and now must use the same monotonic nanosecond clock.
class JankWindow {
public:
    static constexpr Tick duration = 600'000'000'000;
    void add(Tick timestamp, bool big);
    JankCounts counts(Tick now);
private:
    std::deque<JankEvent> events_;
    std::size_t bigCount_{};
};
class Frames {
public:
    // Returns false if the snapshot cannot be joined to the previous history.
    bool ingest(const Latency& sample);
    bool available() const { return last_ != 0; }
    bool jankReady() const { return previousCount_ == 3; }
    Tick latestPresent() const { return last_; }
    FrameWindow take() { auto old = window_; window_ = {}; return old; }
    std::vector<JankEvent> takeJanks() { auto events = std::move(janks_); janks_.clear(); return events; }
private:
    void baseline(const std::vector<Tick>& presents);
    void remember(Tick interval);
    Tick last_{};
    std::array<Tick, 3> previous_{};
    std::size_t previousCount_{}, nextPrevious_{};
    FrameWindow window_;
    std::vector<JankEvent> janks_;
};

struct Memory {
    std::optional<Tick> pss, rss;  // KiB, summed across reported app processes
    std::optional<Tick> virtualSize, swap;  // /proc/<pid>/status VmSize / VmSwap, KiB
};
Memory memory(std::string_view dump, std::string_view processStatus = {});
// Running average for nonnegative metrics; missing data is never treated as zero.
class Average {
public:
    void add(double value, double weight = 1);
    std::optional<double> value() const { return weight_ > 0 ? std::optional(mean_) : std::nullopt; }
private:
    double mean_{}, weight_{};
};

struct MemoryPeak {
    std::optional<Tick> pss;  // Highest observed session PSS, KiB; independent of chart/history retention.
    void observe(const Memory& sample);
};

struct ProcCpu { Tick start{}, ticks{}; };
struct CpuSnapshot {
    Tick total{}, idle{};
    double uptime{}, hz{};
    std::map<int, ProcCpu> processes;
};
struct Cpu {
    std::optional<double> app, device;  // Both 0-100%, denominator: all-core total CPU time
};
CpuSnapshot cpu(std::string_view dump);
Cpu cpuBetween(const CpuSnapshot& base, const CpuSnapshot& next);

struct UiSample { Tick since{}, total{-1}, janky{-1}; };
using UiSnapshot = std::map<int, UiSample>;
struct UiJank { Tick frames{}, janky{}; };
UiSnapshot ui(std::string_view dump);
std::optional<UiJank> uiBetween(const UiSnapshot& base, const UiSnapshot& next);

struct Battery {
    std::optional<double> level, celsius, volts;
    std::string status;
};
Battery battery(std::string_view dump);
struct Thermal {
    std::optional<double> cpu, gpu, skin;
    std::optional<int> status;
};
Thermal thermal(std::string_view service, std::string_view sysfs);
}  // namespace perf
