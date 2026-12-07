#include "metrics.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void check(bool pass, const char* message) {
    if (!pass) throw std::runtime_error(message);
}
bool near(std::optional<double> value, double target) {
    return value && std::abs(*value - target) < 0.001;
}
}

int main() {
    using namespace perf;
    try {
        auto target = foreground("  mCurrentFocus=null\r\n"
            "  mCurrentFocus=Window{abc u0 com.demo/.Main}\r\n"
            "com.demo/com.demo.Main#2\nSurfaceView[com.demo/.Main]#3\n"
            "SurfaceView[com.demo/com.demo.Main](BLAST)#4\n");
        check(target.package == "com.demo" && target.layer.ends_with("(BLAST)#4"), "foreground BLAST selection");
        check(foreground("  mCurrentFocus=Window{abc u0 com.demo/.Main}\n").layer.empty(), "layer missing");

        const std::string focus = "mCurrentFocus=Window{abc u0 com.demo/.Main}\r\n";
        const std::string lookup = "a12bc34 SurfaceView[com.demo/com.demo.Main](BLAST) 01-02 03:04:05.678#41";
        const std::string other = "RequestedLayerState{Background for " + lookup + " parentId=4 relativeParentId=2 z=-1}\n"
            "RequestedLayerState{aa12bc3 SurfaceView[com.demo.other/.Main](BLAST)#42 parentId=4}\n"
            "RequestedLayerState{aa12bc3 SurfaceView[com.demo/.MainOther](BLAST)#43 parentId=4}\n"
            "RequestedLayerState{Window:aa12bc3 type=1 com.demo/.Main#44 parentId=4}\n";
        check(foreground(focus + other).layer.empty(), "background, other package/activity and window wrappers do not match");
        const std::string fallback = "com.demo/com.demo.Main 01-02 03:04:05.123#2";
        const auto base = focus + other + "RequestedLayerState{" + fallback + " parentId=1}\n";
        check(foreground(base).layer == fallback, "timestamped activity fallback preserves exact name");
        const auto selected = foreground(base + "RequestedLayerState{ab12345 SurfaceView[com.demo/.Main]#40 parentId=4}\n"
            "RequestedLayerState{" + lookup + " parentId=4 relativeParentId=2 z=-1}\r\n");
        check(selected.package == "com.demo" && selected.layer == lookup, "wrapped BLAST lookup preserves prefix, timestamp and ID only");
        check(foreground(focus + "RequestedLayerState{" + lookup + "}\n").layer == lookup, "wrapped layer without metadata");
        check(foreground(focus + "SurfaceView - com.demo/.Main#17\n").layer == "SurfaceView - com.demo/.Main#17", "legacy dashed surface");
        check(foreground(focus + "RequestedLayerState{SurfaceView[com.demo/.Main](BLAST) parentId=4}\n").layer.empty(), "missing instance ID");
        check(shellQuote("a'b #1") == "'a'\\''b #1'", "layer lookup is one quoted Android shell argument");

        Frames frames;
        const auto headerOnly = latency("16666666\r\n");
        check(headerOnly.period == 16666666 && headerOnly.presents.empty() && frames.ingest(headerOnly) &&
              !frames.available() && frames.take().frames == 0, "refresh period alone is not a frame");
        auto first = latency("---- TIME: 2026-12-04 10:11:43.399 ----\r\n"
                             "16666667\r\n0 100000000 0\r\n0 9223372036854775807 0\r\n0 0 0\r\n");
        check(first.period == 16666667 && first.presents.size() == 1 && frames.ingest(first), "frame baseline");
        const auto second = latency("16666667\n0 300000001 0\n0 170000000 0\n0 100000000 0\n0 170000000 0\n");
        check(frames.ingest(second) && frames.ingest(second), "overlapping snapshots");
        const auto window = frames.take();
        check(window.frames == 2 && window.gaps == 2 && window.worst == 130000001, "frame counters");
        check(frames.takeJanks().empty(), "fewer than three previous intervals cannot classify jank");
        check(frames.take().frames == 0 && !frames.ingest({16666667, {800000000}}) && frames.take().frames == 0, "idle/history reset");

        const auto mem = memory("** MEMINFO in pid 10 [com.demo] **\n TOTAL PSS: 1024 TOTAL RSS: 4096\n"
                                "** MEMINFO in pid 11 [com.demo:s] **\n TOTAL PSS: 1024 TOTAL RSS: 3072\n");
        check(mem.pss == 2048 && mem.rss == 7168, "multi-process memory");
        check(memory("       TOTAL 1024 512 0 0\n").pss == 1024, "legacy PSS");
        const auto processMem = memory("TOTAL PSS: 2048 TOTAL RSS: 4096\n",
            "PROC_MEMORY 10\r\nVmSize:\t33554432 kB\r\nVmSwap:\t512 kB\r\n"
            "PROC_MEMORY 11\nVmSize: 2048 kB\nVmSwap: 0 kB\n");
        check(processMem.pss == 2048 && processMem.rss == 4096 && processMem.virtualSize == 33556480 && processMem.swap == 512,
              "64-bit virtual memory / VmSwap process aggregation");
        const auto zeroSwap = memory("", "PROC_MEMORY 10\nVmSize: 100 kB\nVmSwap: 0 kB\n");
        check(zeroSwap.swap == 0 && !zeroSwap.pss, "zero swap is available, not missing");
        const auto missingSwap = memory("", "PROC_MEMORY 10\nVmSize: 100 kB\nVmSwap: 30 kB\nPROC_MEMORY 11\nVmSize: 200 kB\n");
        check(missingSwap.virtualSize == 300 && !missingSwap.swap, "missing process field must not become partial total");
        const auto denied = memory("", "PROC_MEMORY 10\nVmSize: 100 kB\nVmSwap: 30 kB\nPROC_MEMORY 11\nPermission denied\n");
        check(!denied.virtualSize && !denied.swap, "permission denied is unavailable");
        check(!memory("", "VmSize: 123 kB\nVmSwap: 456 kB\n").virtualSize, "reject unscoped status");
        const auto invalid = memory("", "PROC_MEMORY 10\nVmSize: 9223372036854775808 kB\nVmSwap: -1 kB\n");
        check(!invalid.virtualSize && !invalid.swap, "reject overflowing and negative status values");
        const auto duplicate = memory("", "PROC_MEMORY 10\nVmSize: 100 kB\nVmSwap: 20 kB\nPROC_MEMORY 10\nVmSize: 100 kB\nVmSwap: 20 kB\n");
        check(duplicate.virtualSize == 100 && duplicate.swap == 20, "deduplicate processes");

        Average average;
        check(!average.value(), "average starts unavailable");
        average.add(std::numeric_limits<double>::quiet_NaN());
        average.add(std::numeric_limits<double>::infinity());
        average.add(-1); average.add(60, 0); average.add(60, -1);
        average.add(60, std::numeric_limits<double>::infinity());
        check(!average.value(), "invalid values and weights do not establish an average");
        average.add(60, 1); average.add(30, 2);
        check(near(average.value(), 40), "FPS average weights unequal sampling intervals");
        average.add(999, -1);
        check(near(average.value(), 40), "invalid sample preserves the average");
        average = {};
        check(!average.value(), "session average resets");
        average.add(0);
        check(near(average.value(), 0), "zero is a valid average");
        Average cpuAverage;
        cpuAverage.add(25, 800); cpuAverage.add(50, 1600);
        check(near(cpuAverage.value(), 125.0 / 3), "CPU average weights total device CPU time");
        Average memoryAverage;
        memoryAverage.add(1); memoryAverage.add(2); memoryAverage.add(3);
        check(near(memoryAverage.value(), 2), "memory average counts fresh readings once");

        MemoryPeak peak;
        peak.observe({});
        check(!peak.pss, "memory peak starts unavailable, not zero");
        auto badMemory = processMem;
        badMemory.pss = -1;
        peak.observe(badMemory);
        check(!peak.pss, "invalid PSS must not establish a peak");
        peak.observe(processMem);
        check(peak.pss == 2048, "memory peak uses PSS, not RSS, virtual memory or swap");
        for (int i = 0; i < 4001; ++i) peak.observe(memory("TOTAL PSS: 1024\n"));
        peak.observe({});
        check(peak.pss == 2048, "memory peak survives decreases, missing values and long sessions");
        peak.observe(memory("TOTAL PSS: 3072\n"));
        check(peak.pss == 3072, "memory peak grows on a new maximum");
        peak = {};
        check(!peak.pss, "memory peak resets for a new session");
        peak.observe(memory("TOTAL PSS: 0\n"));
        check(peak.pss == 0, "zero PSS is a valid sampled peak");

        const auto before = cpu("HZ 100\nUP 10\ncpu 300 0 100 600 0 0 0 0\n"
                                "PROC 4 (proc name)) S 0 0 0 0 0 0 0 0 0 0 100 20 0 0 0 0 0 0 42\n");
        auto after = cpu("HZ 100\nUP 12\ncpu 900 0 300 1400 0 0 0 0\n"
                         "PROC 4 (proc name)) S 0 0 0 0 0 0 0 0 0 0 345 75 0 0 0 0 0 0 42\n");
        const auto usage = cpuBetween(before, after);
        check(near(usage.app, 18.75) && near(usage.device, 50), "CPU uses all-core total time, including idle");
        auto oneCore = after;
        oneCore.processes.at(4).ticks = before.processes.at(4).ticks + 200;
        check(near(cpuBetween(before, oneCore).app, 12.5), "one busy core on an eight-core device is 12.5%");
        auto multiBase = before, multiNext = after;
        multiBase.processes[8] = {100,50};
        multiNext.processes[8] = {100,150};
        check(near(cpuBetween(multiBase, multiNext).app, 25), "sum app and subprocess CPU against whole device");
        auto noHz = after;
        noHz.hz = 0;
        check(near(cpuBetween(before, noHz).app, 18.75), "ratio does not need an assumed core count or CLK_TCK");
        auto zeroCpu = after;
        zeroCpu.processes.at(4).ticks = before.processes.at(4).ticks;
        check(near(cpuBetween(before, zeroCpu).app, 0), "zero app use remains a valid zero");
        auto saturated = after;
        saturated.idle = before.idle;
        saturated.processes.at(4).ticks = before.processes.at(4).ticks + 1600;
        check(near(cpuBetween(before, saturated).app, 100) && near(cpuBetween(before, saturated).device, 100), "all cores saturated is 100%");
        saturated.processes.at(4).ticks++;
        check(!cpuBetween(before, saturated).app, "invalid over-total delta is unavailable, not clamped");
        auto noSystemDelta = after;
        noSystemDelta.total = before.total;
        check(!cpuBetween(before, noSystemDelta).app, "missing total CPU delta is unavailable");
        after.processes.at(4).start++;
        check(!cpuBetween(before, after).app, "PID reuse");

        const auto ui1 = ui("** Graphics info for pid 4 [com.demo] **\nStats since: 20ns\n"
                            "Total frames rendered: 20\nJanky frames: 2 (10%)\nJanky frames (legacy): 99\n");
        auto ui2 = ui1;
        ui2.at(4).total = 40;
        ui2.at(4).janky = 7;
        const auto jank = uiBetween(ui1, ui2);
        check(jank && jank->frames == 20 && jank->janky == 5 && !uiBetween(ui1, ui1), "UI jank deltas");
        ui2.at(4).since++;
        check(!uiBetween(ui1, ui2), "UI reset");

        const auto bat = battery("level: 60\nscale: 100\nvoltage: 4099\ntemperature: 318\nstatus: 2\n");
        check(near(bat.level, 60) && near(bat.celsius, 31.8) && near(bat.volts, 4.099) && bat.status == "charging", "battery units");
        check(!battery("present: false\nlevel: 0\nscale: 100\n").level, "no battery");
        check(!battery("voltage: 4\n").volts, "vendor voltage is not reported in millivolts");
        const auto temp = thermal("Thermal Status: 2\nTemperature{mValue=60.8, mType=0, mName=cpu, mStatus=0}\n",
                                  "cpu-0-usr 69000\ngpuss-0-usr 57000\ngpuss-max-step 97000\n");
        check(temp.status == 2 && near(temp.cpu, 60.8) && near(temp.gpu, 57) && !temp.skin, "thermal HAL and sysfs fallback");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
