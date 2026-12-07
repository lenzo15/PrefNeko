// Bounded system-wide GPU bus capture via the public KGSL counter API.
#include "adreno_gbif.hpp"
#include "kgsl_uapi.hpp"
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <iomanip>
#include <iostream>
#include <thread>
#include <unistd.h>

namespace {
int fail(const char* stage, int error) {
    std::cerr << "GPUBW_ERROR KGSL " << stage << ": " << std::strerror(error) << '\n';
    return 1;
}

struct CounterSession {
    int fd = open("/dev/kgsl-3d0", O_RDWR | O_CLOEXEC);
    size_t acquired = 0;

    ~CounterSession() {
        while (acquired) {
            kgsl::Put p{kgsl::vbifGroup, gbif::events[--acquired], {}};
            ioctl(fd, kgsl::put, &p);
        }
        if (fd >= 0) close(fd);
    }

    bool reserve() {
        // READ alone may return zero for an unassigned event. GET each pair:
        // KGSL shares existing references or reports failure, never evicts.
        for (const auto event : gbif::events) {
            kgsl::Get g{kgsl::vbifGroup, event, 0, 0, 0};
            if (ioctl(fd, kgsl::get, &g) < 0) return false;
            ++acquired;
        }
        return true;
    }

    bool read(gbif::Beats& beats) {
        std::array<kgsl::ReadGroup, gbif::events.size()> group{};
        for (size_t i = 0; i < group.size(); ++i)
            group[i] = {kgsl::vbifGroup, gbif::events[i], 0};
        kgsl::Read r{group.data(), static_cast<unsigned>(group.size()), {}};
        if (ioctl(fd, kgsl::read, &r) < 0) return false;
        for (size_t i = 0; i < group.size(); ++i) beats[i] = group[i].value;
        return true;
    }
};
}  // namespace

int sampleAdrenoGbif() {
    CounterSession counters;
    if (counters.fd < 0) return fail("open /dev/kgsl-3d0", errno);
    kgsl::DeviceInfo info{};
    kgsl::GetProperty prop{kgsl::deviceInfo, &info, sizeof(info)};
    if (ioctl(counters.fd, kgsl::getProperty, &prop) < 0) return fail("DEVICE_INFO", errno);
    if (info.chip_id != gbif::adreno710) {
        std::cerr << "GPUBW_ERROR KGSL chip 0x" << std::hex << info.chip_id
                  << ": no verified bandwidth counter profile\n";
        return 1;
    }
    if (!counters.reserve()) return fail("reserve GBIF counters", errno);
    gbif::Beats before{}, after{};
    if (!counters.read(before)) return fail("baseline GBIF read", errno);
    const auto start = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (!counters.read(after)) return fail("GBIF read", errno);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    auto bytes = gbif::intervalBytes(before, after);
    if (!bytes) {
        // Observed on power collapse: this window is missing, but a later
        // window under load can be valid. Do not latch it as a driver failure.
        std::cerr << "GPUBW_GAP KGSL counter discontinuity\n";
        return 1;
    }
    std::cout << "GPUBW1 " << std::fixed << std::setprecision(9) << seconds << ' '
              << bytes->read << ' ' << bytes->write << ' ' << gbif::bytesPerBeat * 8
              << ' ' << info.chip_id << '\n';
    return 0;
}
