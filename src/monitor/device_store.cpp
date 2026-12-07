#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "device_store.hpp"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace prefneko {
namespace {
constexpr std::string_view header = "PrefNeko devices 2";
constexpr std::string_view legacyHeader = "PrefNeko devices 1";
constexpr size_t maxFile = 4 * 1024 * 1024, maxDevices = 4096;
bool field(std::string_view s) {
    // UTF-8 TSV: no control characters (including delimiters) or embedded NULs.
    return s.size() <= 4096 && std::none_of(s.begin(), s.end(), [](unsigned char c){ return c < 32 || c == 127; }) &&
        (s.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0) > 0);
}
bool valid(const SavedDevice& d) {
    return !d.serial.empty() && field(d.serial) && !d.model.empty() && field(d.model) && field(d.alias);
}
}
std::filesystem::path localDeviceFile() {
    std::wstring dir(32768, L'\0');
    auto n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir.data(), static_cast<DWORD>(dir.size()));
    if (!n || n >= dir.size()) return {};
    dir.resize(n);
    std::filesystem::path base(dir);
    return base.is_absolute() ? base / L"PrefNeko" / L"devices.tsv" : std::filesystem::path{};
}
DeviceStore::DeviceStore(std::filesystem::path path) : path_(std::move(path)) {
    std::error_code ec;
    if (path_.is_absolute()) std::filesystem::create_directories(path_.parent_path(), ec);
    if (!path_.is_absolute() || ec) {
        readOnly_ = "无法访问本地设备设置目录"; return;
    }
    // Only one desktop instance may update this catalog. A second can still sample.
    lock_ = CreateFileW((path_.wstring() + L".lock").c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock_ == INVALID_HANDLE_VALUE) readOnly_ = "设备设置只读，请检查目录权限或关闭其他 PrefNeko 窗口";
}
DeviceStore::~DeviceStore() { if (lock_ && lock_ != INVALID_HANDLE_VALUE) CloseHandle(lock_); }

std::vector<SavedDevice> DeviceStore::load() {
    if (!path_.is_absolute()) return {};
    std::error_code ec;
    if (!std::filesystem::exists(path_, ec) && !ec) return {};
    std::ifstream in(path_, std::ios::binary | std::ios::ate);
    const auto length = in.tellg();
    // Reject invalid/unknown files as a whole. Never overwrite the user's original.
    if (in && length >= 0 && length <= static_cast<std::streamoff>(maxFile)) {
        std::string bytes(static_cast<size_t>(length), '\0');
        in.seekg(0);
        if (in.read(bytes.data(), bytes.size()) && bytes.ends_with('\n')) {
            std::istringstream rows(bytes);
            std::string line;
            std::vector<SavedDevice> records;
            std::set<std::string> seen;
            if (std::getline(rows, line) && (line == header || line == legacyHeader)) {
                const bool legacy = line == legacyHeader;
                while (std::getline(rows, line)) {
                    if (legacy) {
                        // v1 ended each row with a hidden flag. Validate and discard it.
                        if (!line.ends_with("\t0") && !line.ends_with("\t1")) break;
                        line.resize(line.size()-2);
                    }
                    const auto a = line.find('\t'), b = line.find('\t', a + 1);
                    if (a == line.npos || b == line.npos) break;
                    SavedDevice d{line.substr(0,a), line.substr(a+1,b-a-1), line.substr(b+1)};
                    if (records.size() >= maxDevices || !valid(d) || !seen.insert(d.serial).second) break;
                    records.push_back(std::move(d));
                }
                if (rows.eof()) return records;
            }
        }
    }
    readOnly_ = "设备设置无法读取或版本不兼容；原文件已保留，请关闭程序并移走 devices.tsv 后重试";
    return {};
}
void DeviceStore::save(const std::vector<SavedDevice>& records) const {
    if (!readOnly_.empty()) throw std::runtime_error(readOnly_);
    if (records.size() > maxDevices) throw std::runtime_error("本地设备列表超过数量限制");
    std::string bytes(header); bytes += '\n';
    for (const auto& d : records) {
        if (!valid(d)) throw std::runtime_error("设备名称或 ID 过长，或含有不支持的字符");
        bytes += d.serial + '\t' + d.model + '\t' + d.alias + '\n';
        if (bytes.size() > maxFile) throw std::runtime_error("本地设备列表超过大小限制");
    }
    // Unique, same-directory temporary; the previous complete file survives a failed save.
    static std::atomic_uint counter{};
    const auto temp = path_.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
                      std::to_wstring(++counter) + L".tmp";
    auto file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("无法创建临时设备设置文件");
    DWORD written{};
    bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
              written == bytes.size() && FlushFileBuffers(file);
    ok = CloseHandle(file) && ok;
    if (!ok || !MoveFileExW(temp.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp.c_str());
        throw std::runtime_error("无法保存设备设置；旧文件未更改");
    }
}
}
