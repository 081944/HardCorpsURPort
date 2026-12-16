# Hard Corps: Uprising — Android 移植

本项目将 Xbox 360 版《Hard Corps: Uprising》静态重编译为 Android ARM64 原生应用，采用 **D3D 调用接管 + 原生实时 Vulkan 渲染后端**（GPU 插件仅保留同步协议处理，不运行双套绘制）。

当前进展见 [Android 实施记录](docs/android-progress.md)，渲染问题跟踪与修复记录见 [问题清单](docs/rendering-issues.md)，局域网双机联机说明见 [LAN 联机文档](docs/lan-coop.md)。

## 主要特性

- **原生实时 Vulkan 后端**：支持全关卡运行（崛起模式已实机通关），含模板遮罩、深度测试与 Resolve、LRU 纹理槽回收、全量 1,995 支着色器 SPIR-V 缓存、点图元与缺失顶点属性默认值补齐。
- **暂停菜单**（游戏内按 **Back / Menu** 打开，支持手柄与触摸操作）：
  - **显示帧数**：开关右上角 FPS / GPU / CPU / 整帧监控面板。
  - **场景分辨率**：支持原有 / 720p / 900p / 1080p 切换。
  - **角色与界面平滑**：可切换透明边缘平滑滤镜。
  - **节能渲染**：相邻场景合批与泛光中间层原尺寸渲染。
  - **ABXY 布局**：支持 Xbox / 任天堂布局互换。
  - **震动反馈**：四档强度调节。
  - **成就列表**：内置中文成就查看与解锁弹窗。
  - **金手指**（仅本次运行有效）：无敌、无限残机、高跳。
  - **第二屏状态面板**开关。
- **单人关卡内换人与双屏支持**：
  - 支持在单人关卡内实时切换 5 名角色（含 7 套配色）并预加载全角色语音，手柄 **Select** 键可直接循环切换角色。
  - 兼容双屏设备（如 AYN Thor）的独立副屏 `Presentation` 面板，实时显示帧率曲线、性能数据与快捷换人/配色入口。
- **局域网双机联机（实验性）**：复用原版在线大厅与会话协议实现局域网建房、搜房与双机联机。
- **手柄兼容性**：过滤 Android 内置指纹传感器等非手柄设备（如 `gf_input`），避免抢占 1P 槽位。

## 机身数据目录

本仓库**不包含**任何游戏本体、DLC 或提取资源。玩家需自备正版 Xbox 360 资源并放置在机身内部存储的 `Games/HardCorpsUprising/`：

```text
/sdcard/Games/HardCorpsUprising/
├── titleid.txt                         # 58410A18
├── game/                               # default.xex + DataXENON 等本体资源
├── Content/0000000000000000/58410A18/00000002/
│                                       # 3 个原始 DLC STFS 包
├── user_data/                          # 存档、用户资料、成就、离线统计
│   ├── 0000000000000000/58410A18/       # SDK 安装后的 DLC 及 Headers
│   ├── 58410A18/live/stats.toml         # 离线排行榜
│   └── metadata/
├── hcu.toml                            # 运行配置
├── cache/native_renderer/spirv/        # 原生 Vulkan SPIR-V 着色器缓存
└── logs/hcu.log                        # 运行日志
```

Android 应用需授予“所有文件访问”权限。启动后直接校验 `game/default.xex` 的 SHA-256 并进入游戏，缺少授权或本体时会弹窗提示。首次启动会自动将有效 DLC（Title ID `58410A18`，内容类型 `00000002`）安装到 `user_data`。

## 构建与开发

环境要求：PowerShell 7 (`pwsh`)、Android NDK `29.0.14206865`、SDK CMake `3.31.6`、JDK 17+、Gradle Wrapper 8.7。

```powershell
$ErrorActionPreference = 'Stop'
./tools/setup-android-deps.ps1 -Reference <path-to-sdk-reference>
./tools/codegen.ps1
./tools/build-native.ps1
./tools/build-apk.ps1
./tools/deploy-game-data.ps1 -Serial <device-serial>
```

- `generated/`（静态重编译生成的 C++ 代码）、`build/`、`roms/`、SPIR-V、APK、SDK 与动态库均不入库。
- 原生着色器扫描、编译与同步步骤见 [tools/native_renderer/README.md](tools/native_renderer/README.md)。
- 专用运行时源码准备与 Xenos 插件编译：

```powershell
$ErrorActionPreference = 'Stop'
./tools/prepare-rexglue-source.ps1
./tools/build-xenos.ps1
```

## 源码来源与许可

- 游戏 Hook 与 ReXGlue SDK 补丁基于 `saulob/hard-corps-uprising-recompiled`，固定版本见 [src/hcu/UPSTREAM.md](src/hcu/UPSTREAM.md)。
- 本项目采用 **GPL-2.0-only** 许可证，详见 [LICENSE](LICENSE)。SDL3 Java 胶水代码、Volk 及 RenderDoc 头文件保留各自原有版权声明。
