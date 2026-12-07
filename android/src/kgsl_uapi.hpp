// SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note
// Copyright (c) 2018-2021, The Linux Foundation. All rights reserved.
// Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
// Minimal userspace ABI subset from include/uapi/linux/msm_kgsl.h, see THIRD_PARTY_NOTICES.md.
#pragma once
#include <cstddef>
#include <sys/ioctl.h>

namespace kgsl {
struct DeviceInfo {
    unsigned device_id, chip_id, mmu_enabled;
    unsigned long gmem_gpubaseaddr;
    unsigned gpu_id;
    size_t gmem_sizebytes;
};
struct GetProperty { unsigned type; void* value; size_t sizebytes; };
struct Get { unsigned groupid, countable, offset, offset_hi, pad; };
struct Put { unsigned groupid, countable, pad[2]; };
struct ReadGroup { unsigned groupid, countable; unsigned long long value; };
struct Read { ReadGroup* reads; unsigned count, pad[2]; };

constexpr unsigned deviceInfo = 1, vbifGroup = 0x0d;
constexpr auto getProperty = _IOWR(0x09, 0x02, GetProperty);
constexpr auto get = _IOWR(0x09, 0x38, Get);
constexpr auto put = _IOW(0x09, 0x39, Put);
constexpr auto read = _IOWR(0x09, 0x3b, Read);
}  // namespace kgsl
