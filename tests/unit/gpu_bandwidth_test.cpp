#include "gpu_bandwidth.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

int main() {
    try {
        auto v = perf::gpuBandwidth("GPUBW1 1.25 2500000000 625000000 128 2825322496\r\n");
        if (!v || std::abs(v->readGBs - 2) > 1e-9 || std::abs(v->writeGBs - .5) > 1e-9 ||
            v->interval != 1.25 || v->busBits != 128) throw std::runtime_error("Real-duration byte to decimal GB/s conversion");
        auto zero = perf::gpuBandwidth("GPUBW1 1 0 0 256 1");
        if (!zero || zero->readGBs != 0 || zero->writeGBs != 0) throw std::runtime_error("Idle zero is valid");
        for (auto bad : {"", "GPUBW_ERROR Read failed", "GPUBW2 1 1 1 128 1",
             "GPUBW1 0 100 100 128 1", "GPUBW1 5 100 100 128 1",
             "GPUBW1 -1 100 100 128 1", "GPUBW1 1 -100 100 128 1",
             "GPUBW1 1 100 -100 128 1", "GPUBW1 1 nan 100 128 1",
             "GPUBW1 1 inf 100 128 1", "GPUBW1 1 1e999 100 128 1",
             "GPUBW1 1 100 100 0 1", "GPUBW1 1 100 100 17 1",
             "GPUBW1 1 100 100 128 0", "GPUBW1 1 100 100 128 -1", "GPUBW1 1 100 100 128",
             "GPUBW1 1 100 100 128 1 trailing",
             "GPUBW1 1 100 100 128 1\nGPUBW_ERROR failure"}) {
            if (perf::gpuBandwidth(bad)) throw std::runtime_error("Malformed samples must be missing, not zero");
        }
        std::cout << "GPU protocol, actual sampling duration, zero and missing values: PASS\n";
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
