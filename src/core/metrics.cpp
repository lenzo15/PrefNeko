#include "metrics.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <regex>
#include <sstream>
#include <utility>

namespace perf {
namespace {
std::vector<std::string> lines(std::string_view text) {
    std::vector<std::string> result;
    while (!text.empty()) {
        const auto end = text.find('\n');
        auto line = text.substr(0, end);
        if (line.ends_with('\r')) line.remove_suffix(1);
        result.emplace_back(line);
        if (end == text.npos) break;
        text.remove_prefix(end + 1);
    }
    return result;
}

std::optional<Tick> integer(std::string_view text) {
    Tick value;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec == std::errc{} && ptr == text.data() + text.size()) return value;
    return {};
}

// --latency looks up the exact name (including #id), not the debug record printed by --list.
std::string_view latencyLayerName(std::string_view line) {
    constexpr std::string_view wrapper = "RequestedLayerState{";
    if (!line.starts_with(wrapper)) return line; // Legacy --list already prints the lookup key.
    if (!line.ends_with('}')) return {};
    line.remove_prefix(wrapper.size());
    line.remove_suffix(1);
    const auto hash = line.rfind('#');
    if (hash == line.npos) return {};
    const auto end = line.find_first_not_of("0123456789", hash + 1);
    if (hash + 1 == line.size() || end == hash + 1) return {};
    if (end != line.npos && line[end] != ' ' && line[end] != '\t') return {};
    return line.substr(0, end); // Remaining fields (parentId, relativeParentId, z, ...) are metadata.
}

// OEM layer names may start with a hexadecimal window token. Ignore it ONLY for
// matching: stripping it from the query, or searching anywhere inside Background for ..., fails.
std::string_view matchLayerName(std::string_view name) {
    const auto space = name.find(' ');
    if (space != name.npos && space > 0 && name.substr(0, space).find_first_not_of("0123456789abcdefABCDEF") == name.npos)
        name.remove_prefix(space + 1);
    return name;
}

bool activityLayer(std::string_view name, std::string_view component) {
    if (!name.starts_with(component)) return false;
    const auto suffix = name.substr(component.size());
    if (suffix.starts_with('#')) return true;
    // Same component, but with an OEM timestamp between its name and instance ID.
    static const std::regex stamped(R"( [0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]+#[0-9]+)");
    return std::regex_match(suffix.begin(), suffix.end(), stamped);
}

void keepHottest(std::optional<double>& best, double value) {
    if (value >= -40 && value <= 150 && (!best || value > *best)) best = value;
}
}  // namespace

std::string shellQuote(std::string_view text) {
    std::string result = "'";
    for (auto c : text) {
        if (c == '\'') result += "'\\''";
        else result += c;
    }
    return result + "'";
}

Foreground foreground(std::string_view dump) {
    const auto all = lines(dump);
    static const std::regex focus(R"(^\s*mCurrentFocus=Window\{[^}]*?\s([\w.]+)/([\w.$]+)(?=[\s}]))");
    std::smatch match;
    Foreground out;
    std::string activity;
    for (const auto& line : all) {
        if (!std::regex_search(line, match, focus)) continue;
        out.package = match[1].str();
        activity = match[2].str();
        break;
    }
    if (out.package.empty()) return out;
    std::vector<std::string> components{out.package + '/' + activity};
    if (activity.starts_with('.')) components.push_back(out.package + '/' + out.package + activity);
    else if (activity.starts_with(out.package + '.')) components.push_back(out.package + '/' + activity.substr(out.package.size()));

    int best = 0;
    for (const auto& line : all) {
        const auto lookup = latencyLayerName(line);
        const auto name = matchLayerName(lookup);
        for (const auto& component : components) {
            const auto view = "SurfaceView[" + component + ']';
            const bool surface = name.starts_with(view) || activityLayer(name, "SurfaceView - " + component);
            const int score = surface ? (name.find("(BLAST)") != name.npos ? 3 : 2)
                                      : (activityLayer(name, component) ? 1 : 0);
            if (score > best) { best = score; out.layer = lookup; }
        }
    }
    return out;
}

Latency latency(std::string_view dump) {
    Latency result;
    std::istringstream in{std::string(dump)};
    std::string row;
    // Some OEM builds prepend a dumpsys timestamp banner before the refresh period.
    while (std::getline(in, row)) {
        if (row.find_first_not_of(" \t\r") == row.npos) continue;
        if (row.starts_with("---- TIME:")) continue;
        std::istringstream first(row);
        std::string extra;
        if (!(first >> result.period) || result.period <= 0 || first >> extra) return {};
        break;
    }
    if (result.period == 0) return {};
    while (std::getline(in, row)) {
        std::istringstream record(row);
        Tick desired, actual, ready;
        if (record >> desired >> actual >> ready && actual > 0 && actual != INT64_MAX)
            result.presents.push_back(actual);
    }
    auto& frames = result.presents;
    std::sort(frames.begin(), frames.end());
    frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
    return result;
}

void JankWindow::add(Tick timestamp, bool big) {
    // Sampling delivers events in timestamp order. Never count a replay twice.
    if (!events_.empty() && timestamp <= events_.back().present) return;
    events_.push_back({timestamp, big});
    if (big) ++bigCount_;
}
JankCounts JankWindow::counts(Tick now) {
    // Rolling interval: (now - 600 seconds, now]. No short-session extrapolation.
    while (!events_.empty() && events_.front().present <= now - duration) {
        if (events_.front().big) --bigCount_;
        events_.pop_front();
    }
    return {events_.size(), bigCount_};
}
void Frames::remember(Tick interval) {
    previous_[nextPrevious_] = interval;
    nextPrevious_ = (nextPrevious_ + 1) % previous_.size();
    previousCount_ = std::min(previousCount_ + 1, previous_.size());
}
void Frames::baseline(const std::vector<Tick>& presents) {
    last_ = presents.empty() ? 0 : presents.back();
    previous_ = {}; previousCount_ = nextPrevious_ = 0;
    window_ = {}; janks_.clear();
    // Seed the preceding three intervals, but do not count pre-session events.
    const auto start = presents.size() > 4 ? presents.size() - 4 : 0;
    for (std::size_t i = start + 1; i < presents.size(); ++i) remember(presents[i] - presents[i - 1]);
}
bool Frames::ingest(const Latency& sample) {
    const auto& pts = sample.presents;
    if (!last_) {
        baseline(pts);
        return true;
    }
    if (!std::binary_search(pts.begin(), pts.end(), last_)) {
        baseline(pts);  // Do not turn a missing history segment into a fake stall.
        return false;
    }
    for (auto it = std::upper_bound(pts.begin(), pts.end(), last_); it != pts.end(); ++it) {
        const Tick gap = *it - std::exchange(last_, *it);
        ++window_.frames;
        ++window_.gaps;
        window_.worst = std::max(window_.worst, gap);
        if (jankReady()) {
            const long double precedingSum = static_cast<long double>(previous_[0]) + previous_[1] + previous_[2];
            const bool twicePrevious = static_cast<long double>(gap) * 3 > precedingSum * 2;
            // Integer ns: > floor(1e9/12) is exactly > two 24fps frame periods.
            if (twicePrevious && gap > 1'000'000'000 / 12)
                janks_.push_back({*it, gap > 125'000'000});
        }
        remember(gap);  // Current interval must never participate in its own baseline.
    }
    return true;
}

Memory memory(std::string_view dump, std::string_view processStatus) {
    static const std::regex pss(R"(\bTOTAL PSS:\s*(\d+))"), rss(R"(\bTOTAL RSS:\s*(\d+))");
    static const std::regex oldTotal(R"(^\s*TOTAL\s+(\d+)\s+\d+)");
    Memory result, row;
    std::optional<Tick> oldPss;
    bool missingRss = false;
    const auto flush = [&] {
        if (auto p = row.pss ? row.pss : oldPss) {
            result.pss = result.pss.value_or(0) + *p;
            if (row.rss) result.rss = result.rss.value_or(0) + *row.rss;
            else missingRss = true;
        }
        row = {};
        oldPss.reset();
    };
    for (const auto& line : lines(dump)) {
        if (line.find("** MEMINFO in pid ") != line.npos) flush();
        std::smatch match;
        if (std::regex_search(line, match, pss)) row.pss = integer(match[1].str());
        if (std::regex_search(line, match, rss)) row.rss = integer(match[1].str());
        if (std::regex_search(line, match, oldTotal)) oldPss = integer(match[1].str());
    }
    flush();
    if (missingRss) result.rss.reset();

    // Each process marker is emitted even if status cannot be read. Do not report
    // a misleading partial total when any matching process lacks a field.
    static const std::regex pidHeader(R"(^PROC_MEMORY\s+(\d+)\s*$)");
    static const std::regex statusField(R"(^\s*(VmSize|VmSwap):\s*(\d+)\s+kB\s*$)");
    struct ProcessMemory { std::optional<Tick> virtualSize, swap; };
    std::map<Tick, ProcessMemory> processes;
    ProcessMemory* current = nullptr;
    for (const auto& line : lines(processStatus)) {
        std::smatch match;
        if (line.starts_with("PROC_MEMORY")) {
            current = nullptr;
            if (std::regex_match(line, match, pidHeader)) {
                const auto pid = integer(match[1].str());
                if (pid && *pid > 0) current = &processes[*pid];
            }
        } else if (current && std::regex_match(line, match, statusField)) {
            auto value = integer(match[2].str());
            if (match[1] == "VmSize") current->virtualSize = value;
            if (match[1] == "VmSwap") current->swap = value;
        }
    }
    const auto total = [&](auto member) -> std::optional<Tick> {
        if (processes.empty()) return {};
        Tick sum = 0;
        for (const auto& [pid, process] : processes) {
            const auto value = process.*member;
            if (!value || *value > INT64_MAX - sum) return {};
            sum += *value;
        }
        return sum;
    };
    result.virtualSize = total(&ProcessMemory::virtualSize);
    result.swap = total(&ProcessMemory::swap);
    return result;
}

void Average::add(double value, double weight) {
    if (!std::isfinite(value) || value < 0 || !std::isfinite(weight) || weight <= 0) return;
    const double total = weight_ + weight;
    if (!std::isfinite(total)) return;
    mean_ += (value - mean_) * (weight / total);
    weight_ = total;
}

void MemoryPeak::observe(const Memory& sample) {
    if (sample.pss && *sample.pss >= 0 && (!pss || *sample.pss > *pss)) pss = sample.pss;
}

CpuSnapshot cpu(std::string_view dump) {
    CpuSnapshot result;
    for (const auto& line : lines(dump)) {
        if (line.starts_with("UP ")) std::istringstream(line.substr(3)) >> result.uptime;
        else if (line.starts_with("HZ ")) std::istringstream(line.substr(3)) >> result.hz;
        else if (line.starts_with("cpu ")) {
            std::istringstream in(line.substr(4));
            Tick fields[8]{};
            bool valid = true;
            for (auto& field : fields) if (!(in >> field)) { valid = false; break; }
            if (!valid) continue;
            for (auto field : fields) result.total += field;  // Do not re-add guest counters.
            result.idle = fields[3] + fields[4];
        } else if (line.starts_with("PROC ")) {
            const auto open = line.find('('), close = line.rfind(')');
            if (open == line.npos || close == line.npos || close <= open || open < 7) continue;
            int pid{};
            if (!(std::istringstream(line.substr(5, open - 5)) >> pid) || pid <= 0) continue;
            std::istringstream in(line.substr(close + 1));
            std::string field;
            Tick user{}, kernel{}, start{};
            for (int col = 3; col <= 22 && in >> field; ++col) {
                if (col == 14) user = integer(field).value_or(0);
                if (col == 15) kernel = integer(field).value_or(0);
                if (col == 22) start = integer(field).value_or(0);
            }
            if (start > 0) result.processes[pid] = {start, user + kernel};
        }
    }
    return result;
}

Cpu cpuBetween(const CpuSnapshot& base, const CpuSnapshot& next) {
    Cpu result;
    const auto total = next.total - base.total;
    const auto idle = next.idle - base.idle;
    if (base.total <= 0 || total <= 0 || idle < 0 || idle > total) return result;
    result.device = 100.0 * (total - idle) / total;
    // /proc/stat aggregates user+nice+system+idle+iowait+irq+softirq+steal
    // across all cores. Process utime/stime use the same USER_HZ units.
    // Include idle capacity; dividing by busy time would answer a different question.
    Tick used = 0;
    int matched = 0;
    for (const auto& [pid, now] : next.processes) {
        auto before = base.processes.find(pid);
        if (before == base.processes.end() || before->second.start != now.start || before->second.ticks > now.ticks) continue;
        const auto delta = now.ticks - before->second.ticks;
        if (delta > total - used) return result;  // Inconsistent snapshot: n/a, not a fake 100%.
        used += delta;
        ++matched;
    }
    if (matched) result.app = 100.0 * used / total;
    return result;
}

UiSnapshot ui(std::string_view dump) {
    static const std::regex header(R"(\*\* Graphics info for pid (\d+) \[)");
    static const std::regex since(R"(^\s*Stats since:\s*(\d+))");
    static const std::regex total(R"(^\s*Total frames rendered:\s*(\d+))");
    static const std::regex janky(R"(^\s*Janky frames:\s*(\d+))");
    UiSnapshot result;
    UiSample* current = nullptr;
    for (const auto& line : lines(dump)) {
        std::smatch match;
        if (std::regex_search(line, match, header)) {
            current = &result[static_cast<int>(integer(match[1].str()).value_or(0))];
        } else if (current) {
            if (std::regex_search(line, match, since)) current->since = integer(match[1].str()).value_or(0);
            if (std::regex_search(line, match, total)) current->total = integer(match[1].str()).value_or(-1);
            if (std::regex_search(line, match, janky)) current->janky = integer(match[1].str()).value_or(-1);
        }
    }
    return result;
}

std::optional<UiJank> uiBetween(const UiSnapshot& base, const UiSnapshot& next) {
    UiJank result;
    for (const auto& [pid, now] : next) {
        const auto before = base.find(pid);
        if (before == base.end() || now.since <= 0 || now.since != before->second.since || before->second.total < 0 || before->second.janky < 0) continue;
        const auto frames = now.total - before->second.total, janky = now.janky - before->second.janky;
        if (frames < 0 || janky < 0 || janky > frames) continue;
        result.frames += frames;
        result.janky += janky;
    }
    if (!result.frames) return {};
    return result;
}

Battery battery(std::string_view dump) {
    static const std::regex field(R"(^\s*(level|scale|voltage|temperature|status|present):\s*(\S+))");
    std::map<std::string, Tick> values;
    for (const auto& line : lines(dump)) {
        std::smatch match;
        if (!std::regex_search(line, match, field)) continue;
        if (match[1] == "present" && match[2] == "false") return {};
        if (auto value = integer(match[2].str())) values[match[1].str()] = *value;
    }
    Battery result;
    if (values.contains("level") && values["scale"] > 0 && values["level"] >= 0 && values["level"] <= values["scale"])
        result.level = 100.0 * values["level"] / values["scale"];
    if (auto t = values.find("temperature"); t != values.end() && t->second >= -400 && t->second <= 1000)
        result.celsius = t->second / 10.0;
    const Tick millivolts = values["voltage"];
    if (millivolts >= 1000 && millivolts <= 20000) result.volts = millivolts / 1000.0;
    switch (values["status"]) {
        case 2: result.status = "charging"; break;
        case 3: result.status = "discharging"; break;
        case 4: result.status = "not charging"; break;
        case 5: result.status = "full"; break;
    }
    return result;
}

Thermal thermal(std::string_view service, std::string_view sysfs) {
    static const std::regex status(R"(^\s*Thermal Status:\s*(\d+))");
    static const std::regex hal(R"(mValue=(-?\d+(?:\.\d+)?),\s*mType=(\d+))");
    Thermal result, fallback;
    for (const auto& line : lines(service)) {
        std::smatch match;
        if (std::regex_search(line, match, status)) result.status = static_cast<int>(integer(match[1].str()).value_or(-1));
        if (!std::regex_search(line, match, hal)) continue;
        double celsius;
        if (!(std::istringstream(match[1].str()) >> celsius)) continue;
        if (match[2] == "0") keepHottest(result.cpu, celsius);
        if (match[2] == "1") keepHottest(result.gpu, celsius);
        if (match[2] == "3") keepHottest(result.skin, celsius);
    }
    for (const auto& line : lines(sysfs)) {
        std::string name;
        Tick raw;
        if (!(std::istringstream(line) >> name >> raw)) continue;
        for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (name.find("step") != name.npos || name.find("trip") != name.npos ||
            name.find("limit") != name.npos || name.find("throt") != name.npos || raw == 0) continue;
        const double Celsius = raw / 1000.0;
        if (name.find("cpu") != name.npos) keepHottest(fallback.cpu, Celsius);
        else if (name.find("gpu") != name.npos) keepHottest(fallback.gpu, Celsius);
        else if (name.find("skin") != name.npos || name.find("shell") != name.npos) keepHottest(fallback.skin, Celsius);
    }
    if (!result.cpu) result.cpu = fallback.cpu;
    if (!result.gpu) result.gpu = fallback.gpu;
    if (!result.skin) result.skin = fallback.skin;
    return result;
}
}  // namespace perf
