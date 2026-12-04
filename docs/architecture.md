# 模块边界

[返回项目首页](../README.md)

## 依赖方向

```text
desktop / cli
      ↓
prefneko_monitor  (monitor/ + platform/windows/)
      ↓
prefneko_metrics  (core/)

android/src/ → third_party/libGPUCounters
```

- `src/core/`：平台无关的数据类型、指标计算、SurfaceFlinger / CPU / 内存文本解析、GPU 采集协议和设备基础信息解析。不得引入 Windows / ADB / UI 依赖。
- `src/platform/windows/`：Windows 子进程、超时 / 取消、ADB 命令、临时 GPU 采集器部署与清理，以及独立的只读设备信息缓存。
- `src/monitor/`：采样、健康指标与 GPU 工作线程、多设备会话、快照和 CSV 导出。每台设备的历史、平均值、开关与生命周期独立。
- `src/desktop/`：Direct2D / DirectWrite 桌面 UI；切换查看设备只改变视图，不重置采样。
- `src/cli/`：命令行参数和文本输出。
- `android/src/`：有界的设备端采样程序。Windows 程序通过既定协议读取结果，不依赖第三方商业分析器。

内部头文件与实现文件放在同一模块目录，由对应 CMake target 导出所需 include 路径；当前不是对外发布的 C++ SDK，因此没有额外的公共 `include/` 安装目录。

## 需要保持的行为

1. 桌面版启动、新设备接入、切换查看、刷新均不自动开启采样。
2. GPU 带宽默认关闭，只有手动开启且设备开始采样后才探测 / 部署。
3. 单设备阻塞不能阻塞其他设备或 UI；所有 ADB 调用有超时 / 取消。
4. 缺失指标与真实零值严格区分。
5. 历史和 CSV 必须同时按设备序列号、应用上下文隔离。
6. 只清理本工具拥有的设备临时目录，不影响其他分析器。
7. 资源路径相对于可执行文件，不能依赖开发机绝对路径或当前工作目录。

## 基础信息与性能采样隔离\n\n`MonitorFleet::Entry` 为已授权设备持有独立的 `DeviceInfoProbe`。它使用固定序列号的后台线程，在连接 / 重连或显式刷新时读取 Android 属性、CPU present 列表、MemTotal、wm size 与 SurfaceFlinger 的 GLES 渲染器名称；普通发现轮询与视图切换只读缓存。它不依赖 `Monitor` 的采样开关，不执行前台应用 / 帧率 / CPU 使用率 / GPU 计数器查询，不部署任何程序。\n\nADB IO 位于缓存锁与 fleet 锁之外；断线 / 刷新通过代际编号丢弃过期结果，退出统一取消所有工作线程；失败不自动密集重试。离线与读取失败保留已知信息，UI 明示缓存或错误。设备信息快照不进入采样记录和 CSV。\n\n## 目录整理的范围

仅移动工程文件并调整构建、资源、脚本和文档路径；采样与 UI 业务源码不做功能改写。可用本地备份中的源码 SHA-256 清单核对搬迁前后的文件内容。
