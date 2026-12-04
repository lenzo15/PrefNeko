# Third-party notices

## Arm libGPUCounters 2.5

- Source: https://github.com/ARM-software/libGPUCounters
- Pinned commit: `438edc2d42aa1d96e81c4a91875aa7d109544a0e`
- License: MIT, with the original per-file notices retained.
- Vendored directories: `third_party/libGPUCounters/hwcpipe/` and `third_party/libGPUCounters/backend/`.
- Provenance: `third_party/libGPUCounters/UPSTREAM.md`.

The device helper links both hwcpipe and its backend. Their license texts have distinct copyright notices and must both be retained:

| Component | Repository license | Installed license |
| --- | --- | --- |
| libGPUCounters / hwcpipe | `third_party/libGPUCounters/LICENSE.md` | `licenses/libGPUCounters/LICENSE.md` |
| Backend | `third_party/libGPUCounters/backend/LICENSE.md` | `licenses/libGPUCounters/backend/LICENSE.md` |

Copies are also provided alongside the helper under `tools/android/`. Upstream source files are not modified by the directory reorganization.

## External tools

ADB / Android Platform Tools, Visual Studio / Windows SDK, CMake, Ninja, Android NDK and optional Pillow are installed separately. They are not bundled as application dependencies by this project. The test-only fake `adb.exe` is original test code, not Android Platform Tools, and must never enter a release package.

## Main project

PrefNeko's original code is licensed under the GNU General Public License v3.0 (SPDX: `GPL-3.0-only`); see [LICENSE](LICENSE). Third-party components retain their own licenses and copyright notices. Keep this notice, the main-project license, and both MIT license texts when distributing the application or its GPU helper.
