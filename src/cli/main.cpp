#include "adb_win.hpp"
#include "monitor.hpp"

#include <charconv>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace {
std::string number(std::optional<double> value, const char* unit = "", int digits = 1) {
    if (!value) return "n/a";
    std::ostringstream out;
    out << std::fixed << std::setprecision(digits) << *value << unit;
    return out.str();
}
void report(const prefneko::Sample& s, bool gpuEnabled) {
    const auto now = std::chrono::system_clock::to_time_t(s.time);
    std::tm local{};
    localtime_s(&local, &now);
    const auto& h = s.health;
    std::cout << '[' << std::put_time(&local, "%H:%M:%S") << "] " << s.package
        << " | FPS " << number(s.fps) << " @ " << number(s.hz, " Hz", 0)
        << " | Jank " << (s.jank10min ? std::to_string(s.jank10min->jank) : "n/a") << " /10min"
        << " | BigJank " << (s.jank10min ? std::to_string(s.jank10min->bigJank) : "n/a") << " /10min"
        << " | max gap " << number(s.frames.gaps ? std::optional(s.frames.worst / 1e6) : std::nullopt, " ms");
    std::cout << "\n           CPU app " << number(h.cpu.app, "%") << " / device " << number(h.cpu.device, "%")
        << " | RAM PSS " << number(h.memory.pss ? std::optional(*h.memory.pss / 1024.0) : std::nullopt, " MiB")
        << " / Memory peak " << number(s.memoryPeakPss ? std::optional(*s.memoryPeakPss / 1024.0) : std::nullopt, " MiB", 2)
        << " / RSS " << number(h.memory.rss ? std::optional(*h.memory.rss / 1024.0) : std::nullopt, " MiB")
        << " | Virtual Memory " << number(h.memory.virtualSize ? std::optional(*h.memory.virtualSize / 1024.0) : std::nullopt, " MiB", 2)
        << " | Swap Memory " << number(h.memory.swap ? std::optional(*h.memory.swap / 1024.0) : std::nullopt, " MiB", 2)
        << " | Battery " << number(h.battery.level, "%", 0) << ' ' << h.battery.status << ' ' << number(h.battery.celsius, " C") << (h.battery.volts ? " " + number(h.battery.volts, " V", 2) : "")
        << " | Temp CPU " << number(h.thermal.cpu, " C") << " / GPU " << number(h.thermal.gpu, " C")
        << " / skin " << number(h.thermal.skin, " C") << " | Thermal " << (h.thermal.status ? std::to_string(*h.thermal.status) : "n/a")
        << std::endl;
    if (gpuEnabled) {
        std::cout << "           GPU external (whole GPU): read "
            << number(s.gpuBandwidth ? std::optional(s.gpuBandwidth->readGBs) : std::nullopt, " GB/s", 3)
            << " / write " << number(s.gpuBandwidth ? std::optional(s.gpuBandwidth->writeGBs) : std::nullopt, " GB/s", 3)
            << std::endl;
    }
}
}
int main(int argc, char* argv[]) {
    try {
        std::string serial, package;
        int samples = 0;
        bool gpuBandwidth = false;
        for (int i = 1; i < argc; ++i) {
            const std::string key = argv[i];
            if (key == "--help" || key == "-h") {
                std::cout << "Usage: PrefNeko [--serial SERIAL] [--package PACKAGE] [--samples N] [--gpu-bandwidth]\n";
                return 0;
            }
            if (key == "--gpu-bandwidth") { gpuBandwidth = true; continue; }
            if (key != "--serial" && key != "--package" && key != "--samples") throw std::runtime_error("Unknown option: " + key);
            if (++i == argc) throw std::runtime_error("Missing value for " + key);
            const std::string value = argv[i];
            if (key == "--serial") serial = value;
            if (key == "--package") package = value;
            if (key == "--samples") {
                const auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), samples);
                if (ec != std::errc{} || end != value.data() + value.size() || samples < 0) throw std::runtime_error("Invalid sample count.");
            }
        }
        Adb check;
        if (serial.empty()) {
            const auto devices = prefneko::parseDevices(check.run({"devices", "-l"}).text);
            int online = 0;
            for (const auto& d : devices) if (d.state == "device") ++online;
            if (online > 1) throw std::runtime_error("Multiple ADB devices. Specify --serial SERIAL.");
        }
        installInterruptHandler();
        prefneko::Monitor monitor(serial, package);
        monitor.enableGpuBandwidth(gpuBandwidth);
        std::cout << "PrefNeko | Ctrl+C to stop | app CPU: % of whole-device capacity\n";
        auto lastTime = prefneko::Clock::time_point::min();
        std::string lastDevice, lastPackage, lastError, lastGpuStatus;
        int count = 0;
        while (!interrupted() && (!samples || count < samples)) {
            const auto state = monitor.state();
            if (state.error != lastError && !state.error.empty()) std::cout << state.error << std::endl;
            lastError = state.error;
            if (gpuBandwidth && state.gpuBandwidthStatus != lastGpuStatus) {
                std::cout << "[GPU] " << state.gpuBandwidthStatus << std::endl;
                lastGpuStatus = state.gpuBandwidthStatus;
            }
            if (state.selected != lastDevice || state.package != lastPackage) {
                std::cout << "Monitoring " << state.package << " on " << state.selected << std::endl;
                lastDevice = state.selected; lastPackage = state.package;
            }
            if (!state.history.empty() && state.history.back().monotonic > lastTime) {
                lastTime = state.history.back().monotonic;
                report(state.history.back(), gpuBandwidth); ++count;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    } catch (const std::exception& e) {
        std::cerr << "PrefNeko: " << e.what() << '\n'; return 1;
    }
}
