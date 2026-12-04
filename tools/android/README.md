# Prebuilt Android GPU helper

Runtime path: `tools/android/arm64-v8a/prefneko-gpu`, relative to PrefNeko's executable. CMake copies this directory to the build / install tree without changing that contract.

- Source: `android/src/gpu_bandwidth_main.cpp`.
- Dependency: Arm libGPUCounters commit `438edc2d42aa1d96e81c4a91875aa7d109544a0e` (2.5), vendored under `third_party/`.
- ABI: arm64-v8a; minimum Android API 28; static C++ runtime.
- Current bundled helper was built with Android NDK `23.1.7779620`.
- SHA-256: `b4c67a33a411112ee3e00ac2def5fcce283e2c387d2b0511029c7777dbfae877`.

Rebuild from the repository root:

```powershell
.\scripts\build-gpu-helper.ps1 -Ndk "<Android NDK directory>"
```

Keep both `libGPUCounters-LICENSE.md` and `libGPUCounters-backend-LICENSE.md` when distributing the helper. Update the checksum / toolchain provenance after rebuilding. PrefNeko's own helper code is licensed under GPL-3.0-only; see the root [LICENSE](../../LICENSE). Arm dependencies retain their MIT licenses. Distributing the helper requires preserving these notices and complying with GPL-3.0's Corresponding Source requirements.

This directory contains no ADB binary. The fake ADB used in tests must remain outside the application runtime directory.
