// Opt-in integration test: GPU counters only; does not interact with phone UI.
#include "monitor.hpp"
#include "adb_win.hpp"
#include <cmath>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
using namespace std::chrono_literals;
int main(int argc, char** argv) {
    if (argc != 2) { std::cerr << "Usage: gpu_bandwidth_live_test SERIAL\n"; return 2; }
    try {
        const std::string serial=argv[1];
        Adb adb;
        auto directories = [&] {
            auto r=adb.shell(serial, "find /data/local/tmp -maxdepth 1 -name 'prefneko-gpu.*' 2>/dev/null");
            if (!r.ok) throw std::runtime_error("Cannot inspect helper cleanup");
            std::istringstream lines(r.text); std::set<std::string> paths;
            for (std::string line; std::getline(lines,line);) if (!line.empty()) paths.insert(line);
            return paths;
        };
        const auto before=directories();
        {
            prefneko::Monitor monitor(serial);
            const auto waitFor=[&](auto predicate,const char* why) {
                const auto end=prefneko::Clock::now()+15s;
                while (!predicate(monitor.state())) {
                    if(prefneko::Clock::now()>end) {
                        std::cerr << monitor.state().gpuBandwidthStatus << '\n';
                        throw std::runtime_error(why);
                    }
                    std::this_thread::sleep_for(100ms);
                }
            };
            waitFor([](const auto& s){return s.online&&s.history.size()>=2;}, "Normal sampling");
            auto state=monitor.state();
            if(state.gpuBandwidthEnabled||state.gpuBandwidth||directories()!=before)
                throw std::runtime_error("Default off must not deploy a GPU helper");
            for (const auto& s:state.history) if(s.gpuBandwidth) throw std::runtime_error("Default samples not empty");

            auto capture=[&] {
                monitor.enableGpuBandwidth(true);
                waitFor([](const auto& s){return s.gpuBandwidth.has_value();},"Live GPU capture");
                const auto v=monitor.state().gpuBandwidth.value();
                if(!std::isfinite(v.readGBs)||!std::isfinite(v.writeGBs)||v.readGBs<0||v.writeGBs<0||v.interval<.9||!v.busBits)
                    throw std::runtime_error("Invalid live sample");
                std::cout<<"GPU read "<<v.readGBs<<" GB/s / write "<<v.writeGBs<<" GB/s / "<<v.interval<<" s\n";
                waitFor([](const auto& s){return !s.history.empty()&&s.history.back().gpuBandwidth.has_value();},"GPU in history");
            };
            capture();
            monitor.pause(true);
            const auto frozen=monitor.state().history.size();
            std::this_thread::sleep_for(1800ms);
            if(monitor.state().gpuBandwidth||monitor.state().history.size()!=frozen||directories()!=before)
                throw std::runtime_error("Pause must stop sampling and clean deployment");
            monitor.pause(false); capture();
            const auto off=prefneko::Clock::now();
            monitor.enableGpuBandwidth(false);
            if(monitor.state().gpuBandwidth)throw std::runtime_error("Disable must immediately hide live values");
            std::this_thread::sleep_for(2400ms);
            state=monitor.state();
            if(state.gpuBandwidthEnabled||state.gpuBandwidth||directories()!=before)
                throw std::runtime_error("Disable must release helper");
            for(const auto& s:state.history)if(s.monotonic>off+100ms&&s.gpuBandwidth)
                throw std::runtime_error("Stale GPU data after disable");

            // Cancel during setup / in-flight capture; stale results must not return.
            monitor.enableGpuBandwidth(true);
            std::this_thread::sleep_for(300ms);
            monitor.select("__missing_gpu_test_device__");
            std::this_thread::sleep_for(2200ms);
            if(monitor.state().gpuBandwidth||!monitor.state().history.empty()||directories()!=before)
                throw std::runtime_error("Device switch must reject in-flight data and clean old deployment");
            monitor.select(serial); capture();
            monitor.clear();
            if(monitor.state().gpuBandwidth||!monitor.state().history.empty())throw std::runtime_error("Clear invalidates GPU data");
            capture(); // destructor while enabled
        }
        if(directories()!=before)throw std::runtime_error("Destructor helper cleanup");
        std::cout<<"PASS: default off, actual GPU samples, history, pause/resume, disable, in-flight switch, clear, exit cleanup\n";
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
