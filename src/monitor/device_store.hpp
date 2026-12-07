#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace prefneko {
struct SavedDevice {
    std::string serial, model, alias;
    bool hidden{};
};

// Desktop-only, per-user metadata. Samplers and sample histories never enter this API.
std::filesystem::path localDeviceFile();
class DeviceStore {
public:
    explicit DeviceStore(std::filesystem::path path);
    ~DeviceStore();
    DeviceStore(const DeviceStore&) = delete;
    DeviceStore& operator=(const DeviceStore&) = delete;
    std::vector<SavedDevice> load();
    void save(const std::vector<SavedDevice>& records) const;
    const std::string& readOnlyReason() const { return readOnly_; }
private:
    std::filesystem::path path_;
    void* lock_{};
    std::string readOnly_;
};
}
