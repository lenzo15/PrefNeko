// Opt-in integration test. Never disconnects or changes the Android device.
#include "monitor.hpp"
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;
int main(int argc, char* argv[]) {
    if (argc < 2 || argc > 3 || (argc == 3 && std::string_view(argv[2]) != "--memory")) {
        std::cerr << "Usage: monitor_live_test SERIAL [--memory]\n"; return 2;
    }
    try {
        const auto start = prefneko::Clock::now();
        prefneko::Monitor monitor("__prefneko_missing_device__");
        const auto waitFor = [&](auto predicate, const char* failure) {
            const auto deadline = prefneko::Clock::now() + 12s;
            while (!predicate(monitor.state())) {
                if (prefneko::Clock::now() >= deadline) throw std::runtime_error(failure);
                std::this_thread::sleep_for(100ms);
            }
        };
        waitFor([](const auto& s) { return !s.devices.empty(); }, "ADB device list");
        if (monitor.state().online || !monitor.state().history.empty()) throw std::runtime_error("Missing device must remain empty");
        monitor.select(argv[1]);
        waitFor([](const auto& s) { return s.online && s.history.size() >= 3; }, "Live sample timeout");
        const auto real = monitor.state();
        if (real.selected != argv[1] || real.package.empty() || !real.history.back().fps)
            throw std::runtime_error("Actual foreground FPS missing");
        if (argc == 3) {
            waitFor([](const auto& s) {
                if (s.history.empty()) return false;
                const auto& m = s.history.back().health.memory;
                return m.pss && m.virtualSize && m.swap;
            }, "PSS / VmSize / VmSwap sample timeout");
            const auto memoryState = monitor.state();
            const auto& m = memoryState.history.back().health.memory;
            const auto peak = memoryState.history.back().memoryPeakPss;
            if (!peak || *peak < *m.pss || !memoryState.memoryPeak.pss || *memoryState.memoryPeak.pss < *peak)
                throw std::runtime_error("Memory peak must include the current PSS");
            std::cout << "Memory " << *m.pss / 1024.0 << " MiB | Memory peak " << *peak / 1024.0 << " MiB | Virtual Memory " << *m.virtualSize / 1024.0
                      << " MiB | Swap Memory " << *m.swap / 1024.0 << " MiB\n";
        }
        waitFor([](const auto& s) { return !s.history.empty() && s.history.back().jank10min.has_value(); }, "Rolling Jank sample timeout");
        const auto counts = monitor.state().history.back().jank10min.value();
        if (counts.bigJank > counts.jank) throw std::runtime_error("BigJank must be included in Jank");
        std::cout << "Jank " << counts.jank << " /10min | BigJank " << counts.bigJank << " /10min\n";
        waitFor([](const auto& s) { return !s.history.empty() && s.history.back().health.cpu.app.has_value(); }, "Whole-device CPU sample timeout");
        const auto usage = monitor.state().history.back().health.cpu;
        if (*usage.app < 0 || *usage.app > 100 || (usage.device && (*usage.device < 0 || *usage.device > 100)))
            throw std::runtime_error("CPU percentage out of 0-100% range");
        std::cout << "App CPU " << *usage.app << "% of whole device | Device CPU " << usage.device.value_or(-1) << "%\n";
        const auto means = monitor.state().averages;
        if (!means.fps.value() || !means.cpu.value() || *means.fps.value() < 0 ||
            *means.cpu.value() < 0 || *means.cpu.value() > 100 || (argc == 3 && !means.pss.value()))
            throw std::runtime_error("Session averages missing or outside expected range");
        std::cout << "Averages: FPS " << *means.fps.value() << " | CPU " << *means.cpu.value()
                  << "% | PSS " << means.pss.value().value_or(-1) << " MiB\n";
        monitor.pause(true);
        const auto frozen = monitor.state();
        const auto count = frozen.history.size();
        std::this_thread::sleep_for(2500ms);
        if (monitor.state().history.size() != count) throw std::runtime_error("Pause added samples");
        const auto paused = monitor.state();
        if (paused.memoryPeak.pss != frozen.memoryPeak.pss) throw std::runtime_error("Pause changed the memory peak");
        if (paused.averages.fps.value() != frozen.averages.fps.value() ||
            paused.averages.cpu.value() != frozen.averages.cpu.value() ||
            paused.averages.pss.value() != frozen.averages.pss.value())
            throw std::runtime_error("Pause changed session averages");
        monitor.pause(false);
        waitFor([&](const auto& s) { return s.history.size() >= count + 2; }, "Resume timeout");
        const auto resumed = monitor.state();
        if (frozen.memoryPeak.pss && resumed.package == frozen.package &&
            (!resumed.memoryPeak.pss || *resumed.memoryPeak.pss < *frozen.memoryPeak.pss))
            throw std::runtime_error("Resume lowered the memory peak");
        monitor.pause(true);
        monitor.clear();
        const auto cleared = monitor.state();
        if (!cleared.history.empty() || cleared.memoryPeak.pss || cleared.averages.fps.value() ||
            cleared.averages.cpu.value() || cleared.averages.pss.value())
            throw std::runtime_error("Clear must reset records, peak and averages");
        monitor.pause(false);
        if (argc == 3) {
            waitFor([](const auto& s) { return !s.history.empty() && s.history.back().health.memory.pss && s.history.back().memoryPeakPss; },
                    "Fresh memory peak after Clear timeout");
        }
        monitor.select("__prefneko_missing_device__");
        const auto selected = monitor.state();
        if (selected.online || !selected.history.empty() || selected.memoryPeak.pss ||
            selected.averages.fps.value() || selected.averages.cpu.value() || selected.averages.pss.value())
            throw std::runtime_error("Selection must discard old context, peak and averages");
        waitFor([](const auto& s) { return !s.error.empty(); }, "Offline state timeout");
        const auto offline = monitor.state();
        if (offline.memoryPeak.pss || offline.averages.fps.value() || offline.averages.cpu.value() || offline.averages.pss.value())
            throw std::runtime_error("Stale device read restored old peak or averages");
        std::cout << "PASS: missing device, real selection, FPS, memory peak, averages, pause, resume, clear, stale-context rejection ("
                  << std::chrono::duration<double>(prefneko::Clock::now()-start).count() << " s)\n";
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
