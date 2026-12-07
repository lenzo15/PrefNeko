// Bounded, read-only Mali hardware counter capture. No daemon or root.
// Arm libGPUCounters returns counts for each interval, NOT cumulative totals.
#include <hwcpipe/gpu.hpp>
#include <hwcpipe/sampler.hpp>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <string_view>
#include <thread>
#include <unistd.h>

namespace {
int fail(const char* stage, std::error_code ec = {}) {
    std::cerr << "GPUBW_ERROR " << stage;
    if (ec) std::cerr << ": " << ec.message();
    std::cerr << '\n';
    return 1;
}
double value(const hwcpipe::counter_sample& v) {
    return v.type == hwcpipe::counter_sample::type::uint64
        ? static_cast<double>(v.value.uint64) : v.value.float64;
}
}
int sampleAdrenoGbif();

int main(int argc, char** argv) {
    // Also bounds the device process if the ADB host disconnects or is cancelled.
    alarm(4);
    if (argc == 2 && std::string_view(argv[1]) == "--kgsl") return sampleAdrenoGbif();
    if (argc != 1) return fail("Unknown GPU counter backend");
    hwcpipe::gpu gpu(0);
    if (!gpu) return fail("Mali GPU unavailable or driver access denied");
    if (!gpu.bus_width() || gpu.bus_width() % 8) return fail("Invalid GPU bus width");
    hwcpipe::sampler_config config(gpu);
    for (auto counter : {MaliExtBusRdBy, MaliExtBusWrBy})
        if (auto ec = config.add_counter(counter)) return fail("Counter unsupported", ec);
    hwcpipe::sampler<> sampler(config);
    if (auto ec = sampler.start_sampling()) return fail("Start failed", ec);
    if (auto ec = sampler.sample_now()) return fail("Baseline failed", ec);
    const auto start = std::chrono::steady_clock::now();
    double readBytes = 0, writeBytes = 0;
    // Drain every 100ms so 32-bit per-block counters cannot wrap in a long poll.
    for (int i = 0; i < 10; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (auto ec = sampler.sample_now()) return fail("Read failed", ec);
        hwcpipe::counter_sample r, w;
        if (auto ec = sampler.get_counter_value(MaliExtBusRdBy, r)) return fail("Read counter", ec);
        if (auto ec = sampler.get_counter_value(MaliExtBusWrBy, w)) return fail("Write counter", ec);
        const auto rd = value(r), wr = value(w);
        if (!std::isfinite(rd) || !std::isfinite(wr) || rd < 0 || wr < 0)
            return fail("Invalid counter value");
        readBytes += rd; writeBytes += wr;
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (auto ec = sampler.stop_sampling()) return fail("Stop failed", ec);
    // Stable ASCII protocol: duration, interval bytes, bus bits, raw GPU ID.
    std::cout << "GPUBW1 " << std::fixed << std::setprecision(9) << seconds << ' '
              << std::setprecision(0) << readBytes << ' ' << writeBytes << ' '
              << gpu.bus_width() << ' ' << gpu.get_constants().gpu_id << '\n';
    return 0;
}
