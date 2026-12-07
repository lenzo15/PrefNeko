<p align="center">
  <img src="resources/windows/prefneko.svg" width="80" alt="PrefNeko logo">
</p>

<h1 align="center">PrefNeko</h1>

<p align="center"><strong>Let the cat watch your frames.</strong></p>

<p align="center"><a href="README.md">简体中文</a> · English</p>

PrefNeko is a native Windows tool for monitoring performance on physical Android devices. Track FPS and jank in real time, monitor multiple devices at once, and export your data to CSV.

[Quick start](#quick-start) · [Usage guide (Chinese)](docs/usage.md) · [Metrics and GPU support (Chinese)](docs/metrics.md) · [Build from source](#build-and-test)

## Features

- **Multi-device monitoring:** Start, pause, and resume sampling on each device independently. Switching between device views doesn't interrupt sampling.
- **Local device list:** Manage remembered devices by ADB serial directly on the overview cards. All remembered devices are listed, including offline devices. Rename or forget a device inline. These actions don't change the phone. Only device settings persist; closing with sample history requires confirmation.
- **CSV export:** Export one device's records or combine records from multiple devices into a single CSV. Records remain available after a device disconnects. Export anything you want to keep before closing the app.
- **GPU bandwidth monitoring:** Optionally measure read and write bandwidth on Mali / Immortalis or a verified Adreno 710 KGSL device (chip ID 0x07010000) that exposes hardware counters. This is off by default. The readings are for the entire GPU, not for an individual app.

## Quick start

1. Install **Android Platform Tools** and make sure `adb.exe` is on your PATH. Enable USB or wireless debugging on your Android device and authorize the ADB connection.
2. If you have the portable build, double-click **`PrefNekoUI.exe`**. If you only have the source, follow the [build instructions](#build-and-test) below first. You can also use `scripts/start-ui.cmd` to launch the build from the repository.
3. Click **开始采样** (Start sampling) on a device card. The desktop app discovers devices at launch, but won't start collecting performance data until you ask it to. Newly connected devices also wait for you to start sampling.

A local build produces this portable directory:

```text
dist/PrefNeko-windows-x64/
├── PrefNekoUI.exe
├── PrefNeko.exe
├── start-ui.cmd
├── start.cmd
├── LICENSE                 # Full GPL-3.0 license
├── tools/android/          # GPU collector and licenses; keep with the app
├── licenses/
└── docs/
```

For the CLI, open PowerShell in the portable directory and run `.\PrefNeko.exe`. Sampling starts immediately; press **Ctrl+C** to stop. If multiple devices are connected, use `--serial` to select one. See [CLI usage (Chinese)](docs/usage.md#cli-版) for more options.

## Build and test

You'll need Windows x64, Visual Studio 2022 with the **Desktop development with C++** workload, and CMake 3.21 or later. From the repository root, run:

```powershell
.\scripts\build.ps1 -Install
```

The script prefers Visual Studio's bundled CMake, configures and builds the project, runs the automated tests, and creates the portable directory. You can also run CMake directly:

```powershell
cmake --preset windows-x64
cmake --build --preset windows-release --parallel
ctest --preset windows-release
cmake --install build/windows-x64 --config Release
```

See the [development guide (Chinese)](docs/development.md) for the full steps and instructions for rebuilding the Android GPU collector.

## Repository layout

```text
src/
  core/                    # Platform-independent metrics, calculations, and GPU protocol
  monitor/                 # Sampling sessions, device management, and CSV export
  platform/windows/        # ADB subprocesses and GPU collector deployment on Windows
  cli/                     # Command-line entry point
  desktop/                 # Windows desktop UI
tests/
  unit/                    # Metrics and export unit tests
  integration/             # Simulated multi-device and lifecycle tests
  live/                    # Opt-in tests with physical devices
  support/                 # Mock ADB for tests; not shipped
android/src/               # Android GPU collector source (standalone NDK project)
resources/windows/         # Icon, resource scripts, and DPI manifest
scripts/                   # Build, launch, and icon generation scripts
cmake/                     # Install and packaging rules
docs/                      # Usage, metrics, development, and architecture guides
third_party/libGPUCounters/ # Pinned upstream source and licenses
tools/android/             # Prebuilt GPU collector and provenance notes
build/                     # Generated build cache and test artifacts (not tracked)
dist/                      # Generated portable builds (not tracked)
```

## Documentation

- [Usage guide (Chinese)](docs/usage.md)
- [Metrics, GPU bandwidth, and jank (Chinese)](docs/metrics.md)
- [Development, testing, and packaging (Chinese)](docs/development.md)
- [Architecture (Chinese)](docs/architecture.md)
- [Contributing](CONTRIBUTING.md)
- [Third-party notices](THIRD_PARTY_NOTICES.md)

## License

Except where otherwise noted for third-party components, PrefNeko is licensed under the **GNU General Public License v3.0** (SPDX: `GPL-3.0-only`). See [LICENSE](LICENSE) for the full terms.

The software is provided without warranty. When redistributing it, retain the license and copyright notices and comply with the GPL-3.0 requirements for providing Corresponding Source, including the necessary build scripts. The generated `dist/` directory is excluded by `.gitignore`; this does not change those obligations.

Arm libGPUCounters and its backend are distributed under their respective MIT license notices. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for details.
