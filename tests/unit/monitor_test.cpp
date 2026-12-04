#include "monitor.hpp"
#include <fstream>
#include <cmath>
#include <iostream>
#include <stdexcept>

int main() {
    try {
        const auto devices = prefneko::parseDevices("List of devices attached\r\n"
            "host:123 device product:x model:Pixel_8 device:y transport_id:1\r\n"
            "usb unauthorized\r\nother offline\r\n");
        if (devices.size() != 3 || devices[0].model != "Pixel 8" || devices[1].state != "unauthorized")
            throw std::runtime_error("device parser");
        const auto path = std::filesystem::temp_directory_path() /
            ("prefneko-csv-test-" + std::to_string(prefneko::Clock::now().time_since_epoch().count()) + ".csv");
        prefneko::Sample sample;
        sample.time = std::chrono::system_clock::now();
        sample.serial = "=test";
        sample.package = "com.example,\"demo\"";
        sample.fps = 59.7;
        sample.interval = 1.2;
        sample.frames.frames = 72;
        sample.jank10min = perf::JankCounts{7,3};
        sample.health.cpu.app = 25.0;
        sample.gpuBandwidth = perf::GpuBandwidth{2.5, 0.75, 1.02, 128};
        sample.health.memory.pss = 2048;
        sample.memoryPeakPss = 3072;
        sample.health.memory.virtualSize = 33554432;
        sample.health.memory.swap = 512;
        auto zero = sample;
        zero.jank10min = perf::JankCounts{};
        zero.gpuBandwidth = perf::GpuBandwidth{0, 0, 1, 128};
        auto unavailable = sample;
        unavailable.jank10min.reset();
        unavailable.gpuBandwidth.reset();
        auto zeroPeak = sample, missingPeak = sample;
        zeroPeak.health.memory.pss = 0; zeroPeak.memoryPeakPss = 0;
        missingPeak.health.memory.pss.reset(); missingPeak.memoryPeakPss.reset();
        prefneko::exportCsv(path, {sample, zero, unavailable, zeroPeak, missingPeak});
        std::ifstream input(path, std::ios::binary);
        const std::string csv((std::istreambuf_iterator<char>(input)), {});
        input.close();
        std::filesystem::remove(path);
        if (csv.find("\"'=test\"") == csv.npos || csv.find("\"com.example,\"\"demo\"\"\"") == csv.npos ||
            csv.find("59.700") == csv.npos || csv.find("25.000") == csv.npos || csv.find("2.000") == csv.npos)
            throw std::runtime_error("CSV export");
        if (csv.find("rss_mib,virtual_memory_mib,swap_memory_mib,battery_pct") == csv.npos ||
            csv.find(",2.000,3.000,,32768.000,0.500,") == csv.npos)
            throw std::runtime_error("CSV virtual/swap columns and KiB-to-MiB conversion");
        if (csv.find("frames,jank_10min,bigjank_10min,max_gap_ms") == csv.npos ||
            csv.find(",72,7,3,") == csv.npos || csv.find("stutter_gt") != csv.npos || csv.find("ui_janky") != csv.npos)
            throw std::runtime_error("CSV uses only requested rolling Jank algorithm");
        if (csv.find(",72,0,0,") == csv.npos || csv.find(",72,,,") == csv.npos)
            throw std::runtime_error("CSV distinguishes zero Jank from missing frame data");
        if (csv.find("cpu_app_pct_of_device,cpu_device_pct") == csv.npos || csv.find("per_core") != csv.npos)
            throw std::runtime_error("CSV CPU denominator is whole-device capacity");
        if (csv.find("pss_mib,memory_peak_mib,rss_mib") == csv.npos ||
            csv.find(",25.000,,0.000,0.000,,32768.000,0.500,") == csv.npos ||
            csv.find(",25.000,,,,,32768.000,0.500,") == csv.npos)
            throw std::runtime_error("CSV memory peak units and zero/missing distinction");
        if (csv.find("gpu_external_read_gb_s,gpu_external_write_gb_s,gpu_bandwidth_window_s") == csv.npos)
            throw std::runtime_error("GPU CSV header");
        if (csv.find(",2.500,0.750,1.020\r\n") == csv.npos ||
            csv.find(",0.000,0.000,1.000\r\n") == csv.npos || csv.find(",,,\r\n") == csv.npos)
            throw std::runtime_error("GPU CSV decimal GB/s, idle zero and missing distinction");
        prefneko::State retained;
        if (retained.gpuBandwidthEnabled || retained.gpuBandwidth || retained.gpuBandwidthStatus != "已关闭")
            throw std::runtime_error("GPU sampling must default off");
        for (int i = 0; i < 3602; ++i) {
            auto point = sample;
            point.health.memory.pss = i == 0 ? 8192 : 1024;
            retained.memoryPeak.observe(point.health.memory);
            retained.averages.pss.add(*point.health.memory.pss / 1024.0);
            point.memoryPeakPss = retained.memoryPeak.pss;
            retained.history.push_back(point);
            if (retained.history.size() > 3600) retained.history.pop_front();
        }
        if (retained.memoryPeak.pss != 8192 || retained.history.front().health.memory.pss != 1024 ||
            retained.history.back().memoryPeakPss != 8192)
            throw std::runtime_error("Session peak must survive history eviction");
        const auto mean = retained.averages.pss.value();
        if (!mean || std::abs(*mean - 3609.0 / 3602) > 1e-9)
            throw std::runtime_error("Session average must retain samples evicted from history");
        return 0;
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
