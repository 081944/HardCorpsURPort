# Hard Corps: Uprising — Android 移植

工作目录：`D:\Port\HardCorpsURPort`。本项目将 Xbox 360 版静态重编译为 ARM64，当前默认使用 D3D 调用接管的原生实时 Vulkan 后端，GPU 插件保留同步协议处理。

当前进度见 [Android 实施记录](docs/android-progress.md)，未解决的显示问题和修复顺序见 [问题清单](docs/rendering-issues.md)。原生实时开发版已安装，标题、主菜单、选角、首关和移动/射击已经运行，UI 透明度及颜色等显示问题仍待修复。内置 Turnip 在此设备上游戏画面黑屏，默认关闭。

## 机身数据目录

所有游戏数据固定放在机身内部存储的 `Games/HardCorpsUprising/`，不使用 SD 卡或 `Android/data` 保存游戏数据：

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
├── cache/                              # Xenos 与 Mesa 着色器缓存
├── logs/hcu.log
└── deployment.json                     # 最近一次 PC 数据部署校验记录
```

Android 应用必须获得“所有文件访问”权限。应用没有独立的开始界面：启动后直接校验 `game/default.xex` 的 SHA-256 并进入游戏，只有缺少授权或本体时才弹窗说明。首次启动会把有效 DLC 安装到 `user_data`，生成 SDK 枚举需要的 Headers。DLC 必须为 Title ID `58410A18`、内容类型 `00000002`。

绘制固定走系统 Vulkan；内置 Turnip 的驱动库仍打包在 APK 中（`assets/turnip-26-r8`），但不再提供运行时切换，因为该驱动在本作上呈现黑屏。

## 暂停菜单

游戏运行中按 **Back / Select / Menu** 键打开暂停菜单（Start 留给游戏，标题界面需要它）。菜单内用十字键移动、A 确认、B 返回游戏，也可以直接触摸操作：

- **显示帧数**：开关右上角 FPS / GPU / CPU / 整帧面板，默认开启。
- **ABXY 布局**：开启后 A↔B、X↔Y 互换，即任天堂布局。
- **继续游戏 / 退出游戏**：退出需要再按一次确认。

暂停由原生负责：`hcu::native_backend::Present()` 在 guest 交换线程上等待，游戏停在帧边界，覆盖层仍可操作。两个选项写入应用私有 `SharedPreferences`（`hcu.xml`），覆盖安装后保留。

## 第二屏

AYN Thor 的第二块屏是独立显示器（displayId 4，1080×1240@120，带 `FLAG_PRESENTATION`），应用用标准 `Presentation` 在其上显示面板，不占用游戏窗口。默认显示运行状态：大号 FPS 与最近 3 秒帧率曲线、GPU / CPU 主线程 / 整帧 / 进程 CPU、绘制调用、纹理与管线数、暂停状态与当前按键布局。面板窗口设为 `FLAG_NOT_FOCUSABLE`，点第二屏不会把手柄输入焦点抢走；暂停菜单里的“第二屏状态面板”可关闭它。

第二屏受 `FLAG_SECURE` 保护，`adb screencap -d 4` 抓不到内容，只能用真机目视验收。

应用图标由根目录 `icon.jpg` 生成，重新生成：

```powershell
python tools/make-icon.py
```

## 本机开发

使用 PowerShell 7，NDK `29.0.14206865`、SDK CMake `3.31.6`、JDK 17 或以上及 Gradle wrapper 8.7。构建和 SDK 源码放 E 盘，避免占满 D 盘。

```powershell
$ErrorActionPreference = 'Stop'
./tools/setup-android-deps.ps1
./tools/codegen.ps1
./tools/build-native.ps1
./tools/gradle.ps1 -GradleArguments ':app:compileDebugJavaWithJavac','--console=plain'
./tools/deploy-game-data.ps1 -Serial c53b4da
```

上述任务编译原生库及 Java 类、同步机身数据，不生成 APK。原生库在 `E:\HardCorpsURPort_build\native\libhcu.so`。部署脚本只同步本体及 DLC，不覆盖已有配置、存档、缓存或日志。

当前通过目录联接使用 Alice 参考工程的 Android SDK 与 AdrenoTools，生成代码沿用上游默认寄存器配置。没有接入 Renut 或 Alice 专属游戏模块。`setup-android-deps.ps1` 记录实际使用的 SDK 动态库指纹。

源码现由本地 Git 管理，初始基线包含当前原生后端和已知未验证改动，后续按问题逐项提交。`generated/` 为约 145 MB 的游戏生成代码，使用 `tools/codegen.ps1` 重建，不入库；ROM、捕获、着色器和 APK 同样不入库。原生着色器构建及 Games 部署目录见 [renderer 说明](tools/native_renderer/README.md)。

## 专用运行时源码

```powershell
$ErrorActionPreference = 'Stop'
./tools/prepare-rexglue-source.ps1
./tools/build-xenos.ps1
```

源码准备固定官方 SDK 的 `f5337cdc947ff6d4c4196737e2c807a48f2a1fc2`，依次应用 37 个通用及 POSIX/Vulkan 补丁，记录补丁和源码差异指纹。`build-xenos.ps1` 使用参考 Android 运行时及固定 glslang 子模块构建独立 GPU 插件，再复制到本工程 JNI 库目录。不会修改参考 SDK。

官方 v0.10.0 的平台实现不能直接替代本地 Android SDK；完整运行时仍需补齐 Android 平台实现。当前 GPU 插件保留 Android 设备函数表布局，通过 `vkGetDeviceProcAddr` 获取补丁新增的 `vkCmdCopyImage`。APK 生成和安装测试已获本轮授权，使用 `tools/build-apk.ps1`。

## 源码来源

游戏 Hook 和 SDK 补丁来自 `saulob/hard-corps-uprising-recompiled`，固定版本见 [UPSTREAM.md](src/hcu/UPSTREAM.md)，许可证为 GPL-2.0-only，见 [LICENSE](LICENSE)。Android 壳参考本机 Alice 工程，SDL Java 和 RenderDoc 头文件保留了原有版权说明。
