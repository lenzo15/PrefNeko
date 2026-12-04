#include "device_info_adb.hpp"
#include "adb_win.hpp"

namespace prefneko {
namespace {
// Static properties only. No process metrics, frame timings, counter access or deployment.
constexpr auto basicCommand=R"(printf 'PNINFO1\nmanufacturer='; getprop ro.product.manufacturer;
printf 'model='; getprop ro.product.model;
printf 'android='; getprop ro.build.version.release;
printf 'sdk='; getprop ro.build.version.sdk;
printf 'soc_vendor='; getprop ro.soc.manufacturer;
printf 'soc='; getprop ro.soc.model;
printf 'platform='; getprop ro.board.platform;
printf 'abi='; getprop ro.product.cpu.abilist;
printf 'cores='; cat /sys/devices/system/cpu/present 2>/dev/null;
printf '\nmem_kib='; awk '/^MemTotal:/ {print $2; exit}' /proc/meminfo;
printf '\n'; wm size 2>/dev/null; true)";
constexpr auto rendererCommand=R"(printf 'PNGLES1\n'; dumpsys SurfaceFlinger 2>/dev/null | grep -m 1 'GLES:'; true)";
}
DeviceInfoProbe::DeviceInfoProbe(std::string serial):serial_(std::move(serial)) {
    worker_=std::jthread([this](std::stop_token stop){run(stop);});
}
DeviceInfoProbe::~DeviceInfoProbe() {
    requestStop();
    if(worker_.joinable())worker_.join();
}
void DeviceInfoProbe::requestStop() {
    worker_.request_stop();changed_.notify_all();
}
DeviceInfoState DeviceInfoProbe::state() const {
    std::lock_guard lock(mutex_);return state_;
}
void DeviceInfoProbe::setOnline(bool online) {
    {
        std::lock_guard lock(mutex_);
        if(online_==online)return;
        online_=online;++generation_;
        state_.loading=online;
        state_.error.clear();
    }
    changed_.notify_all();
}
void DeviceInfoProbe::refresh() {
    {
        std::lock_guard lock(mutex_);
        ++generation_;state_.loading=online_;state_.error.clear();
    }
    changed_.notify_all();
}
void DeviceInfoProbe::run(std::stop_token stop) {
    unsigned completed=0;
    while(!stop.stop_requested()) {
        unsigned version;
        {
            std::unique_lock lock(mutex_);
            changed_.wait(lock,stop,[&]{return online_&&generation_!=completed;});
            if(stop.stop_requested())return;
            version=generation_;
        }
        try {
            Adb adb;
            const auto basic=adb.shell(serial_,basicCommand,stop);
            {
                std::lock_guard lock(mutex_);
                if(stop.stop_requested())return;
                if(!online_||version!=generation_)continue;
                if(!basic.ok) {
                    state_.error="设备信息读取失败，按 F5 重试";
                    state_.loading=false;state_.queried=true;completed=version;
                    continue;
                }
                state_.data=perf::deviceInfo(basic.text); // Publish inexpensive facts first.
            }
            const auto renderer=adb.shell(serial_,rendererCommand,stop);
            {
                std::lock_guard lock(mutex_);
                if(stop.stop_requested())return;
                if(!online_||version!=generation_)continue;
                state_.data.gpu=renderer.ok?perf::deviceGpuRenderer(renderer.text):std::string{};
                state_.error=!state_.data.available()?"设备未提供基础信息":
                    !renderer.ok?"GPU 型号读取失败，按 F5 重试":std::string{};
                state_.loading=false;state_.queried=true;completed=version;
            }
        } catch(const std::exception&) {
            std::lock_guard lock(mutex_);
            if(stop.stop_requested())return;
            if(!online_||version!=generation_)continue;
            state_.error="设备信息读取失败，按 F5 重试";
            state_.loading=false;state_.queried=true;completed=version;
        }
    }
}
} // namespace prefneko
