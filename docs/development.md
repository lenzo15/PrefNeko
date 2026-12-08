# 开发、测试与发布目录

[返回项目首页](../README.md)

## 环境

- Windows x64，Visual Studio 2022（含 MSVC、Windows SDK、C++ 桌面开发组件）。
- CMake 3.21+；PowerShell 脚本优先发现 VS 自带的 CMake / Ninja，不硬编码本机路径。
- 日常 Windows 构建无需 Android NDK、Python 或真实手机。
- 真机测试另需 PATH 中的 `adb.exe` 和已授权的设备。

## Windows 构建

```powershell
.\scripts\build.ps1 -Install
# 可选：调试构建；-CMake 可覆盖工具路径
.\scripts\build.ps1 -Configuration Debug
```

等价命令：

```powershell
cmake --preset windows-x64
cmake --build --preset windows-release --parallel
ctest --preset windows-release
cmake --install build/windows-x64 --config Release
```

所有构建均在源码目录之外进行：

| 内容 | 路径 |
| --- | --- |
| CMake 缓存 | `build/windows-x64/` |
| 程序与测试可执行文件 | `build/windows-x64/bin/Release/`（Debug 同理） |
| 内部静态库 | `build/windows-x64/lib/Release/` |
| 测试专用假 ADB | `build/windows-x64/test-support/adb/Release/adb.exe` |
| 可运行的便携目录 | `dist/PrefNeko-windows-x64/` |

`scripts/build.ps1` 默认运行测试；`-SkipTests` 只供本地快速迭代，提交 / 发布前必须补跑。
`-Install` 生成便携目录，不创建安装程序，也不上传或发布到任何外部服务。更新已运行的发布目录前，请先导出历史并关闭相应程序。

## 自动化测试

```powershell
ctest --preset windows-release
ctest --preset windows-release -L unit
ctest --preset windows-release -L integration
```

- `tests/unit/`：指标与设备信息解析、Jank、GPU 协议、CSV 空值 / 零值和聚合口径。
- `tests/integration/monitor_fleet_test.cpp`：通过隔离的假 ADB 驱动真实后台线程，覆盖默认不采样、显式开始、多设备并发、同包名隔离、热插拔、授权、暂停、GPU、清空、导出和退出；同时验证基础信息异步加载、缓存、重连刷新、读取失败及与采样的隔离。只读基础信息与性能 / 部署命令使用独立测试日志。
- `tests/integration/device_management_test.cpp`：使用临时配置和假 ADB 测试同型号 / 同名设备、旧版设备文件兼容、删除后重新发现、重启、配置损坏 / 只读、退出保护及确认后清理。
- Windows 下另有 `cli_help_test`，验证 `PrefNeko --help` 的应用标识及正常退出；两个 EXE 的 Windows 文件属性均包含 PrefNeko 产品名称。
- 默认 CTest **不连接真实设备**，不部署真机采集器。
- 假 `adb.exe` 只能留在 test-support 目录；禁止把它复制到应用目录或加到用户的全局 PATH。

可选的 Windows 原生窗口测试（需要允许创建私有桌面的窗口站，不切换用户桌面，不移动鼠标）：

```powershell
$b = "build/windows-x64"
& "$b/bin/Release/desktop_devices_ui_test.exe" "$b/bin/Release/PrefNekoUI.exe" "$b/test-support/adb/Release/adb.exe"
```

测试会把新构建的 UI 与假 ADB 复制到专用临时目录，只为测试进程设置临时 `LOCALAPPDATA`，验证旧设置中的设备可见，在总览卡片重命名、确认或取消删除，验证管理操作不弹窗，并在主窗口内验证退出确认层（默认取消、Esc、再次关闭、Tab/Enter 确认及无历史直接退出）；不会替换便携包或读取用户设备设置。需要交互试用新版本时，可直接启动 `build/windows-x64/bin/Release/PrefNekoUI.exe` 而不执行 install（普通启动使用本机 ADB 和用户设置）。

Linux / macOS 可使用支持 C++20 的编译器和 Ninja 运行平台无关的四项核心测试（不构建桌面程序）：

```sh
cmake --preset core-tests
cmake --build --preset core-tests
ctest --preset core-tests
```

## 真机测试（显式选择执行）

```powershell
.\build\windows-x64\bin\Release\monitor_live_test.exe <ADB设备号>
.\build\windows-x64\bin\Release\monitor_live_test.exe <ADB设备号> --memory
.\build\windows-x64\bin\Release\monitor_fleet_live_test.exe
.\build\windows-x64\bin\Release\gpu_bandwidth_live_test.exe <支持外部带宽计数器的ADB设备号>
```

这些测试不操作手机 UI，但会实际读取性能数据；GPU 测试会临时部署采集器。多设备真机并发测试需连接至少两台设备。可在配置时设置 `-DPREFNEKO_BUILD_LIVE_TESTS=OFF`，不生成真机测试程序。

## Android GPU 采集器

Android 工程独立于 Windows 工程，源码位于 `android/src/`，依赖固定版本的 `third_party/libGPUCounters/`。预构建产物在 `tools/android/arm64-v8a/prefneko-gpu`。

```powershell
.\scripts\build-gpu-helper.ps1 -Ndk "C:\Android\ndk\<版本>"
# 可显式指定工具
.\scripts\build-gpu-helper.ps1 -Ndk "<NDK目录>" -CMake "<cmake.exe>" -Ninja "<ninja.exe>"
```

ABI：arm64-v8a；最低 Android API 28；静态 C++ 运行库。脚本输出到 `build/android-gpu/`，成功后更新预构建采集器。更新二进制后，应同步 `tools/android/README.md` 中的 SHA-256、NDK 版本和来源信息，再重建 / 安装 Windows 发布目录。

## 图标

`resources/windows/prefneko.svg` 是品牌图标源文件，也是中英文 README 使用的图标。Windows 桌面 EXE 内嵌由它生成的多尺寸 `prefneko.ico`；窗口、任务栏和侧栏品牌位共用这项资源。侧栏「实时监控」中的脉搏线是功能图标，不是品牌标志。更新 SVG 后，用 Python 和 Pillow 重新生成 ICO：

```powershell
python .\scripts\make_icon.py
```

脚本从自身位置解析仓库路径，不依赖运行时当前目录。Pillow 只用于开发，不随应用运行。

## 发布边界

`cmake/Install.cmake` 使用明确的安装清单：仅安装两个应用、启动脚本、Android 采集器、文档、主项目 `LICENSE` 和第三方许可。不安装测试程序、假 ADB、缓存、备份、导出记录或源码工作目录。

发布前：
1. 确认所有测试通过，默认采样 / GPU 均关闭。
2. 从 `dist/PrefNeko-windows-x64/` 启动验证，不只验证构建目录。
3. 保留 `tools/` 和 `licenses/`，不要仅拷贝 EXE。
4. 保留根目录 `LICENSE`（`GPL-3.0-only`）和第三方声明；分发二进制时遵守 GPL-3.0 的对应源码提供要求，包括必要的构建脚本和依赖源码。
5. 检查没有真实设备序列号、应用记录、私人路径或凭据被加入版本控制。

## 本地迁移备份

迁移前的工程、导出记录和历史备份应保留在工程目录之外的独立归档中，不应提交或打包。旧 CMake 缓存包含旧路径，请使用当前 presets 从空构建目录重新生成，不要把旧缓存或旧程序复制回当前工程。
