#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "monitor_fleet.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace std::chrono_literals;
using namespace prefneko;
namespace {
void check(bool pass, const char* msg) { if (!pass) throw std::runtime_error(msg); }
void devices(const char* ids) { check(SetEnvironmentVariableA("PREFNEKO_FAKE_DEVICES", ids), "set devices"); }
template<class F> void until(F f, const char* msg) {
    const auto end = Clock::now() + 10s;
    while (!f()) {
        check(Clock::now() < end, msg);
        std::this_thread::sleep_for(40ms);
    }
}
DeviceOverview row(MonitorFleet& fleet, const std::string& id) {
    for (auto& item : fleet.state(false).devices) if (item.device.serial == id) return std::move(item);
    return {};
}
std::string bytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {(std::istreambuf_iterator<char>(in)), {}};
}
struct TempDir {
    std::filesystem::path path;
    ~TempDir() { std::error_code ec; std::filesystem::remove_all(path, ec); }
};
}
int main() {
    try {
        TempDir temp{std::filesystem::temp_directory_path()/("prefneko-devices-" + std::to_string(GetCurrentProcessId()) +
                                                              "-" + std::to_string(GetTickCount64()))};
        check(std::filesystem::create_directory(temp.path), "create isolated test directory");
        auto file = temp.path / "devices.tsv";
        devices("-");
        {
            MonitorFleet empty({},file);
            check(empty.state().devices.empty() && empty.state().detail.selected.empty() && empty.close(), "empty catalog");
        }
        // Both values of the v1 flag are accepted, neither filters a device.
        std::ofstream(file,std::ios::binary) << "PrefNeko devices 1\nA\tModel\t旧名 A\t1\nB\tModel\t旧名 B\t0\n";
        devices("AB");
        SetEnvironmentVariableA("PREFNEKO_FAKE_SAME_MODEL", "1");
        SetEnvironmentVariableA("PREFNEKO_FAKE_UNAUTHORIZED", nullptr);
        SetEnvironmentVariableA("PREFNEKO_FAKE_SLOW", nullptr);
        {
            MonitorFleet fleet("A", file);
            until([&]{return fleet.state(false).connected == 2;}, "discover both devices");
            check(row(fleet,"A").device.model == row(fleet,"B").device.model, "identical models");
            check(fleet.state().detail.devices.size()==2 && fleet.state().detail.selected=="A" &&
                  row(fleet,"A").alias=="旧名 A" && row(fleet,"B").alias=="旧名 B","all legacy devices and aliases loaded");
            check(fleet.renameDevice("A","实验 📱") && fleet.renameDevice("B","实验 📱"), "identical UTF-8 aliases");
            const auto model = row(fleet,"A").device.model;
            check(bytes(file)=="PrefNeko devices 2\nA\t"+model+"\t实验 📱\nB\t"+model+"\t实验 📱\n","save only serial, model and alias");
            fleet.pause("A",false);
            until([&]{return row(fleet,"A").state.sampleCount > 0;}, "first sample");
            fleet.select("B");
            check(fleet.state().detail.selected == "B", "select independent B");
            const auto first = fleet.samples("A").front().monotonic;
            const auto count = row(fleet,"A").state.sampleCount;
            check(!fleet.close(), "running data prompts even viewing empty B");
            until([&]{return row(fleet,"A").state.sampleCount > count;}, "cancel changes neither sampling nor history");
            fleet.pause("A",true);
            devices("B"); fleet.refresh();
            until([&]{return row(fleet,"A").device.state == "offline";}, "A offline");
            check(!fleet.close() && fleet.samples("A").front().monotonic == first, "stopped offline history protected");
            check(fleet.renameDevice("B","另一个") && row(fleet,"A").alias == "实验 📱", "rename scoped by ID");
            devices("AB"); fleet.refresh();
            until([&]{return row(fleet,"A").device.state == "device";}, "rediscover A");
            check(fleet.state(false).devices.size()==2 && row(fleet,"A").alias=="实验 📱" &&
                  fleet.samples("A").front().monotonic == first, "rediscovery preserves settings and histories");
            const auto settings = bytes(file);
            const auto csv = temp.path/"samples.csv";
            exportCsv(csv,fleet.samples());
            const auto exported = bytes(csv);
            check(fleet.close(true) && fleet.samples().empty(), "confirmed close drops all histories");
            check(bytes(file)==settings && !exported.empty() && bytes(csv)==exported, "close leaves settings and exports intact");
        }
        devices("B");
        {
            MonitorFleet fleet("A", file);
            until([&]{return row(fleet,"B").state.online;}, "restart");
            check(row(fleet,"A").device.state=="offline" && fleet.state().detail.devices.size()==2 &&
                  row(fleet,"A").alias=="实验 📱" && row(fleet,"B").alias=="另一个" &&
                  fleet.samples().empty() && !row(fleet,"A").state.samplingStarted, "restart restores metadata only");
            devices("AB"); fleet.refresh();
            until([&]{return row(fleet,"A").state.online;}, "reconnect restored A");
            fleet.pause("B",false);
            until([&]{return !fleet.samples("B").empty();}, "sample B");
            check(fleet.forget("A") && row(fleet,"A").device.serial.empty(), "forget A");
            devices(nullptr); fleet.refresh();
            until([&]{return !fleet.state(false).error.empty();}, "inconclusive ADB list");
            devices("ABC"); fleet.refresh();
            until([&]{return row(fleet,"C").state.online;}, "poll A still connected");
            check(row(fleet,"A").device.serial.empty() && bytes(file).find("实验")==std::string::npos, "no immediate rediscovery or retained alias");
            devices("BCD"); fleet.refresh();
            until([&]{return row(fleet,"D").state.online;}, "observe A disconnected");
            devices("ABCD"); fleet.refresh();
            until([&]{return row(fleet,"A").state.online;}, "A newly connected");
            check(row(fleet,"A").alias.empty() && !row(fleet,"A").state.samplingStarted &&
                  fleet.samples("A").empty() && !fleet.samples("B").empty(), "fresh A and independent B");
            {
                MonitorFleet reader({},file); // Writer lock prevents two instances clobbering a catalog.
                check(!reader.forget("B") && row(reader,"B").alias=="另一个", "failed saves do not apply destructive changes");
                check(reader.close(), "settings and devices alone do not prompt");
            }
            check(fleet.forget("B") && fleet.samples().empty() && fleet.close(), "explicit deletion drops only B; then close directly");
        }
        devices("-");
        {
            MonitorFleet fleet({},file);
            check(row(fleet,"B").device.serial.empty() && row(fleet,"A").device.serial=="A", "deletion survives restart and other entries remain");
            check(fleet.close(), "no data exits without confirmation");
        }
        for (const std::string invalid : {"PrefNeko devices 0\n", "PrefNeko devices 1\nA\tModel\tOld\t1\nbad\n",
                                          "PrefNeko devices 1\nA\tM\t\t0", "PrefNeko devices 1\nA\tM\tOld\t2\n",
                                          "PrefNeko devices 2\nA\tM\tOld\t1\n", "PrefNeko devices 2\nA\tM\n"}) {
            std::ofstream(file,std::ios::binary|std::ios::trunc) << invalid;
            devices("B");
            MonitorFleet fleet({},file);
            until([&]{return row(fleet,"B").state.online;}, "discover despite bad catalog");
            check(!fleet.state().settingsError.empty() && row(fleet,"A").device.serial.empty() &&
                  !fleet.renameDevice("B","X") && bytes(file)==invalid, "unknown/corrupt settings are not applied or overwritten");
        }
        std::cout << "PASS local device management, settings recovery and atomic exit decisions\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
}
