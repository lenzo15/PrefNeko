<p align="center">
  <img src="resources/windows/prefneko.svg" width="80" alt="PrefNeko 图标">
</p>

<h1 align="center">性能猫 · PrefNeko</h1>

<p align="center"><strong>猫帮你盯帧。</strong></p>

<p align="center">简体中文 · <a href="README.en.md">English</a></p>

Windows 原生 Android 真机性能监控工具，实时看帧率与卡顿，多设备并行采样，一键导出 CSV。

[快速开始](#快速开始) · [使用指南](docs/usage.md) · [指标与 GPU 支持](docs/metrics.md) · [源码构建](#构建与测试)

## 主要功能

- **多设备监控**：多台设备可同时采样，分别开始、暂停或继续。切换查看设备不会中断采样。
- **本地设备列表**：在设备总览的卡片上直接重命名、隐藏或删除条目；点击「显示已隐藏设备」可恢复显示。条目按 ADB 设备号区分。只保存设备设置，不保存采样历史；有未清空的记录时关闭窗口会先确认。
- **CSV 导出**：支持导出单台设备的记录，也可以把多台设备的记录合并到一个文件。设备断开后仍可导出，退出程序前请保存需要的记录。
- **GPU 带宽监控**：在开放硬件计数器的 Mali / Immortalis 或[已验证的 Adreno 710 KGSL 设备](docs/metrics.md)上，可按需开启 GPU 读写带宽采样（默认关闭）。数据反映整机 GPU 的读写带宽，不区分应用。

## 快速开始

1. 安装 **Android Platform Tools**，确保 `adb.exe` 在 PATH 中。打开手机的 USB 或无线调试，并完成 ADB 授权。
2. 如果已有便携包，双击 **`PrefNekoUI.exe`**；如果手上只有源码，先按下方的[构建步骤](#构建与测试)生成便携包。仓库内也可通过 `scripts/start-ui.cmd` 启动。
3. 在设备卡片上点 **开始采样**。桌面版启动时只发现设备，不自动采样；新接入的设备也默认待开始。

本地构建生成的便携目录：

```text
dist/PrefNeko-windows-x64/
├── PrefNekoUI.exe
├── PrefNeko.exe
├── start-ui.cmd
├── start.cmd
├── LICENSE                 # GPL-3.0 完整许可证
├── tools/android/          # GPU 采集器及许可，需与程序一起保留
├── licenses/
└── docs/
```

想用命令行？在便携目录运行 `./PrefNeko.exe` 即开始采样（PowerShell），按 **Ctrl+C** 停止。多台设备时用 `--serial` 指定目标，详见 [CLI 用法](docs/usage.md#cli-版)。

## 构建与测试

Windows x64，Visual Studio 2022 的“使用 C++ 的桌面开发”工作负载，CMake 3.21+：

```powershell
# 在仓库根目录执行；也可从任意目录使用脚本的绝对路径。
.\scripts\build.ps1 -Install
```

脚本优先使用 Visual Studio 自带的 CMake，执行配置、编译、自动化测试，再生成便携目录。也可直接使用 CMake：

```powershell
cmake --preset windows-x64
cmake --build --preset windows-release --parallel
ctest --preset windows-release
cmake --install build/windows-x64 --config Release
```

完整步骤及 Android 采集器重建方法见 [开发指南](docs/development.md)。

## 仓库布局

```text
src/
  core/                    # 平台无关的指标解析、计算与 GPU 协议
  monitor/                 # 采样会话、多设备管理、CSV
  platform/windows/        # Windows ADB 子进程与 GPU 部署
  cli/                     # 命令行入口
  desktop/                 # Windows 桌面 UI
tests/
  unit/                    # 指标与导出单元测试
  integration/             # 模拟设备并发、生命周期测试
  live/                    # 需主动运行的真机测试
  support/                 # 测试专用假 ADB，不进入发布包
android/src/               # Android GPU 采集器源码（独立 NDK 工程）
resources/windows/         # 图标、资源脚本和 DPI manifest
scripts/                   # 构建、启动、图标生成脚本
cmake/                     # 安装 / 发布目录规则
docs/                      # 使用、指标、开发与架构说明
third_party/libGPUCounters/ # 固定版本的上游源码与许可
tools/android/             # 预构建 GPU 采集器与来源说明
build/                     # 生成的构建缓存和测试产物（不提交）
dist/                      # 可运行的便携发布目录（不提交）
```

## 文档

- [使用指南](docs/usage.md)
- [指标口径、GPU 与 Jank](docs/metrics.md)
- [开发、测试与打包](docs/development.md)
- [模块边界](docs/architecture.md)
- [贡献指南](CONTRIBUTING.md)
- [第三方许可](THIRD_PARTY_NOTICES.md)

## 许可证

除另行标明的第三方组件外，PrefNeko 使用 **GNU General Public License v3.0**（SPDX：`GPL-3.0-only`），完整条款见 [LICENSE](LICENSE)。

本软件不提供任何担保。分发时请保留许可证与版权声明，并遵守 GPL-3.0 的对应源码提供要求，包括必要的构建脚本。`dist/` 是本地生成的发布目录，已由 `.gitignore` 排除；忽略构建产物不免除分发时的源码提供义务。

Arm libGPUCounters 及其 backend 使用各自保留的 MIT 许可，详见 [第三方声明](THIRD_PARTY_NOTICES.md)。
