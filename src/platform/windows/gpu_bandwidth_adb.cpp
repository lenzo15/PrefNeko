#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "gpu_bandwidth_adb.hpp"
#include "metrics.hpp"
#include <algorithm>
#include <sstream>

namespace prefneko {
namespace {
std::string utf8(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}
std::string trim(std::string value) {
    const auto last = value.find_last_not_of(" \t\r\n");
    if (last == value.npos) return {};
    value.resize(last + 1);
    return value;
}
}
std::filesystem::path gpuHelperPath() {
    std::wstring path(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!n || n >= path.size()) return {};
    path.resize(n);
    return std::filesystem::path(path).parent_path() / "tools" / "android" / "arm64-v8a" / "prefneko-gpu";
}
GpuBandwidthProbe::~GpuBandwidthProbe() { reset(); }
void GpuBandwidthProbe::reset() {
    if (!remote_.empty()) {
        // remote_ is only set after validating mktemp's exact prefix and suffix.
        // Kill only a still-running executable from OUR private directory, never by name.
        const auto dir = perf::shellQuote(remote_);
        const auto exe = perf::shellQuote(remote_ + "/probe");
        const auto pidFile = perf::shellQuote(remote_ + "/pid");
        adb_.shell(serial_, "if read -r pid 2>/dev/null <" + pidFile +
            "; then case \"$pid\" in ''|*[!0-9]*) ;; *) if [ \"$(readlink /proc/$pid/exe)\" = " +
            exe + " ]; then kill \"$pid\" 2>/dev/null; fi;; esac; fi; rm -rf " + dir, {}, true);
        remote_.clear();
    }
    serial_.clear();
}
bool GpuBandwidthProbe::prepare(const std::string& serial, std::stop_token stop) {
    reset(); serial_ = serial; error_.clear();
    const auto helper = gpuHelperPath();
    if (!std::filesystem::is_regular_file(helper)) {
        error_ = "缺少 tools/android/arm64-v8a/prefneko-gpu"; return false;
    }
    const auto probe = adb_.shell(serial,
        "if [ -e /dev/mali0 ]; then echo MALI; elif [ -e /dev/kgsl-3d0 ]; then echo KGSL; "
        "else echo NONE; fi; getprop ro.product.cpu.abilist", stop);
    if (!probe.ok) { error_ = "GPU 检测失败：ADB 连接中断或超时"; return false; }
    std::istringstream info(probe.text);
    std::string driver, abis;
    info >> driver >> abis;
    if (driver != "MALI" && driver != "KGSL") {
        error_ = "未检测到可访问的 Mali 或 Adreno KGSL 驱动节点"; return false;
    }
    kgsl_ = driver == "KGSL";
    if (("," + abis + ",").find(",arm64-v8a,") == std::string::npos) {
        error_ = "暂不支持此设备 ABI，需要 arm64-v8a"; return false;
    }
    const auto folder = adb_.shell(serial, "mktemp -d /data/local/tmp/prefneko-gpu.XXXXXX", stop);
    const auto path = trim(folder.text);
    const std::string prefix = "/data/local/tmp/prefneko-gpu.";
    if (!folder.ok || !path.starts_with(prefix) || path.size() != prefix.size() + 6 ||
        !std::all_of(path.begin() + prefix.size(), path.end(), [](unsigned char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        })) {
        error_ = "无法创建设备端临时采集目录"; return false;
    }
    remote_ = path;
    if (!adb_.run({"-s", serial, "push", utf8(helper), remote_ + "/probe"}, stop).ok ||
        !adb_.shell(serial, "chmod 700 " + perf::shellQuote(remote_ + "/probe"), stop).ok) {
        error_ = "GPU 采集器部署失败"; return false;
    }
    return true;
}
std::optional<perf::GpuBandwidth> GpuBandwidthProbe::sample(std::stop_token stop) {
    windowGap_ = false;
    if (remote_.empty()) return {};
    const auto result = adb_.shell(serial_, "echo $$ > " + perf::shellQuote(remote_ + "/pid") +
        "; exec " + perf::shellQuote(remote_ + "/probe") + (kgsl_ ? " --kgsl" : ""), stop);
    if (!result.ok && kgsl_ && trim(result.text) == "GPUBW_GAP KGSL counter discontinuity") {
        windowGap_ = true;
        error_ = "KGSL 计数器不连续（可能休眠或重置）；当前窗口无效，等待下次采样";
        return {};
    }
    auto value = result.ok ? perf::gpuBandwidth(result.text) : std::nullopt;
    if (!value) {
        error_ = "GPU 计数器不可用：驱动不支持、权限受限或连接中断";
        const auto at = result.text.find("GPUBW_ERROR ");
        if (at != std::string::npos) {
            auto detail = result.text.substr(at + 12, 180);
            std::replace(detail.begin(), detail.end(), '\r', ' ');
            std::replace(detail.begin(), detail.end(), '\n', ' ');
            error_ = "GPU 计数器不可用：" + trim(detail);
        }
    }
    return value;
}
}
