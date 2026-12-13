# Android 实施记录

日期：2026-12-12。设备：`c53b4da`，AYN Thor，QCS8550。开发 APK 已安装，系统 Vulkan 已通过标题、主菜单、选角、第一关画面及存档创建测试。尚未完成全关卡及性能验收。

## 最新状态：原生实时 Vulkan 已切换

当前安装版默认 `hcu_native_renderer = true`，D3D 调用进入原生 renderer，`null` GPU 插件仅处理同步协议。已经在真机运行标题、菜单、选角、首关和移动/射击，保留 FPS / GPU / CPU 主线程 / 整帧面板。原生 GPU 时间戳已接通。

UI 模板遮罩修复已安装，用户确认当前主菜单看起来正常。当前处理过场直升机旋翼与舱门不动，按 [问题清单](rendering-issues.md) 逐项修复。骨骼输入的 USCALED 改动已包含在安装版，但用户确认动画问题仍存在。下文较早的 Xenos 测试记录保留为历史，不代表当前默认绘制路径。

当前 UI 修复 APK SHA-256：`D085BB2A2248040FE1BB603F7CB65CB27DD9A847F612CF98276848065F918AB2`。原基线 APK SHA-256：`D34737DE5A06878428C6D07181CAF2FEA588B92DFAD8231A70E272EA078788CE`。GPU 插件 SHA-256：`29F8F4177BC659F83AA020E0F22F4B2635F73409978FA741BECD4DA2F5655C15`。运行时仍为原参考预编译 SDK。

## 启动流程：去掉开始界面

2026-12-12：去掉带标题、状态文字、授权按钮、Turnip 开关和“校验并启动”按钮的开始界面。`LauncherActivity` 变成无界面入口，`onCreate` 只设黑底窗口，`onResume` 直接校验并进入 `MainActivity`；弹窗只用于三种阻塞情况：未授予“所有文件访问”、`game/default.xex` 不存在（给出完整路径）、`default.xex` SHA-256 与上游不一致。授权返回后自动继续。`MainActivity` 不再读取 `turnip` / `driverDirectory` extras，固定传入系统 Vulkan。Turnip 资源仍留在 `assets`，可在后续清理中删除以缩小 APK。

## 暂停菜单、图标与按键布局

2026-12-12：APK 图标改用项目根目录 `icon.jpg`，`tools/make-icon.py` 生成自适应图标（108dp 画布内 72% 安全区前景 + `#0B1A16` 底色）与各密度传统/圆形图标，`AndroidManifest` 声明 `icon` / `roundIcon`。

暂停菜单为覆盖在 SDL Surface 之上的 Android 视图（`PauseMenuView`），由 Back / Select / Menu 键打开（Start 留给游戏，标题界面需要）。暂停由原生实现：`hcu::native_backend::Present()` 在 guest 交换线程上等待，游戏因此停在帧边界，Android 覆盖层仍可交互；`nativeSetPaused` 由 `MainActivity` 调用。菜单项：显示帧数（默认开）、ABXY 布局（任天堂布局，A↔B、X↔Y）、继续游戏、退出游戏（两段确认）。选项存于应用 `SharedPreferences`（`hcu.xml`：`fps_overlay`、`nintendo_abxy`），重装保留，`adb install -r` 不会清空。ABXY 交换在 `MainActivity.dispatchKeyEvent` 重写按键码，物理与注入事件都生效，日志里的 `key=` 为映射后键码。

真机验证（`c53b4da`）：启动无开始界面直接进游戏；选角画面按 Select 菜单出现、游戏画面冻结（暂停期间 `HCU native LIVE frame` 计数停止，7 秒内未推进），退出菜单后继续播放；帧数开关隐藏/恢复右上角面板并写入配置；开启任天堂布局后注入 A（96）日志为 `key=97 (raw=96)`，游戏内按键提示随之互换。

## 拓展屏（第二屏）

2026-12-12：设备暴露两个内部显示器。displayId 0 是游戏用屏幕（1080×1920，60/120Hz）；displayId 4 名为 `Screen-2`（1080×1240，120Hz），带 `FLAG_PRESENTATION`、触摸为 EXTERNAL，横屏逻辑区域 1240×1080，即 `sw468dp w538dp h444dp 369dpi`。当前该显示被 `rip.moth.cocoonshell/.ExternalDisplayActivity` 占据；`screencap -d 4` 返回 0 字节（该显示为 `FLAG_SECURE`），因此第二屏画面只能用真机目视，证据看 `dumpsys window windows`。

实现走标准 `Presentation`：`SecondScreen` 选取 `FLAG_PRESENTATION` 且可用的显示器，`SecondScreenPanel` 在 4Hz 刷新。窗口加 `FLAG_NOT_FOCUSABLE`，避免抢走手柄焦点：`dumpsys` 确认第二屏 `mCurrentFocus` 仍是 cocoonshell，`mObscuringWindow` 为 `com.hcu.port`，窗口 frame 1240×1080、`HAS_DRAWN`、`isVisible=true`。暂停菜单第三项可开关面板（`second_screen`，默认开）。

面板 v1 内容：运行/暂停状态、大号 FPS 与最近 3 秒帧率曲线、GPU 时间、CPU 主线程、整帧、进程 CPU、绘制调用、纹理/管线、当前按键布局与操作提示。数据来自 `hcu::performance::Read()` 与 `hcu::native_backend::FrameCounters()`，JNI `nativeGetStats()` 返回 10 个 double。

注意：`dev.nxnative.android.origamiking` 也会在该显示上创建 presentation 窗口，同屏只能有一个在顶；我们的窗口当前是顶层。

## 已完成

- `hcu_android_manifest.toml` 使用已校验的 `roms/extracted/default.xex`，保留上游默认 codegen 配置。生成 275 个文件，codegen 成功退出；全部游戏生成代码已通过 NDK ARM64 编译。
- 建立 `com.hcu.port` 的 Gradle/CMake/SDL Java 工程，复用 Alice 的 Android SDK、AdrenoTools、驱动加载、线程处理。没有编入 Renut、换装、UE3 流送等专属模块。
- 接入上游离线 Live、排行榜、成就 ID 0 别名、标题 Start 按键修复、原生 CRT 加速。标题 Start 与存档创建已运行验证；完整离线服务尚待验收。
- 启动入口无界面：`LauncherActivity` 只做存储授权与 `default.xex` SHA-256 校验，通过后立刻进入 `MainActivity`，仅缺权限或本体时弹窗。Turnip 切换已移除，固定系统 Vulkan。初版以实体手柄为主，尚未接入虚拟手柄及完整设置页。
- 所有游戏数据路径固定为机身 `/storage/emulated/0/Games/HardCorpsUprising/`；ROM、原始 DLC、存档、配置、元数据、缓存及日志均位于该目录。Turnip 的可执行库解压到应用内部供 Android 加载，缓存仍在 Games。
- 原始 DLC 放在 `Content/0000000000000000/58410A18/00000002/`。启动时验证包的签名类型、Title ID 和内容类型，再通过 SDK `InstallContent` 安装到 `user_data/0000000000000000/58410A18/` 并生成 Headers。
- 已部署 8,346 个本体目录文件（包含 8,345 个游戏文件及 `_stfs_manifest.json`），共 1,007,695,446 字节；3 个 DLC 包共 40,091,648 字节。真机 XEX 和 3 个 DLC 的 SHA-256 与本机一致，文件数量一致。部署不覆盖已有 `hcu.toml`、存档、缓存或日志。
- `tools/prepare-rexglue-source.ps1` 已应用 37 个通用及 Linux/POSIX/Vulkan 补丁到固定 SDK 基线，再次执行验证补丁集及源码差异指纹通过。

## 编译验证

- NDK `29.0.14206865`，CMake `3.31.6`，ARM64 Release；`tools/build-native.ps1` 成功生成 `E:\HardCorpsURPort_build\native\libhcu.so`，链接启用 `--no-undefined`。
- `llvm-readelf` 确认为 ELF64 / AArch64，全部 LOAD 段对齐 `0x4000`（16 KB）。库大小 39,558,744 字节，SHA-256 `8F07B85939C738DAC5EA4D3A896882CAD3E905B107FE40DE6AD673971CCB8034`。
- `tools/gradle.ps1 -GradleArguments ':app:compileDebugJavaWithJavac','--console=plain'` 成功。
- `tools/deploy-game-data.ps1 -Serial c53b4da` 成功，记录保存在机身 `deployment.json` 及 PC `build/deploy/deployment.json`。
- 完整过程日志位于 `E:\HardCorpsURPort_data\`：`codegen.log`、`native-build.log`、`java-build.log`、`deploy.log`、`sdk-patches.log`、`sdk-patches-recheck.log`。

## 运行时基线与尚存问题

当前使用参考工程 `D:\Port\AliceMadnessReturnsPort\third_party\rexglue-android-arm64`，通过目录联接引用，没有修改参考 SDK。动态库指纹记录在 `build/android-sdk-baseline.json`：

| 文件 | SHA-256 |
|---|---|
| `librexruntimerd.so` | `E3ABEB3F4EA52269FEE1B91ABE86DEFF7233D127EFDAB6925C0D11D56E72C238` |
| `librexgpu-xenosrd.so` | `453CC22DC19EF2967AC22883A66AA7944F14D58513ED9159394E6DA8FF7E1DAF` |

官方 SDK `v0.10.0` / `f5337cdc947ff6d4c4196737e2c807a48f2a1fc2` 只有有限的 Android 宏支持，缺少参考 Android SDK 暴露的 `memory/thread/filesystem::AndroidInitialize` 等平台实现；UI CMake 也仍选用 `surface_gnulinux.cpp`。因此“对官方源码套 Linux 补丁后直接产出参考 Android SDK”的假设不成立。下一步要补齐平台移植或找回该预编译 SDK 对应源码，再构建带 HCU 补丁的运行时。

补丁源码在 `E:\HardCorpsURPort_build\rexglue-sdk-src`（仓库 `third_party/rexglue-sdk-src` 为联接），指纹在该目录 `.hcu-android-patches.json`。完整 Android 运行时仍未替换；后续已独立编译并替换带 `0034` 等补丁的 GPU 插件，见下节。

## 真机黑屏与输入排查

- 用户报告有声、标题黑屏及手柄无响应。关闭异步编译后仍黑屏；Vulkan 提交计数持续增长，F3 调试叠层能够显示。系统 Vulkan 与内置 Turnip 的对照中，只有系统驱动正常显示游戏画面，因此启动器已默认关闭 Turnip。其余参数同时固定为已验证组合：853×480 客体视频模式、1×渲染、同步着色器、传统 render pass、2× MSAA 兼容模式（主机使用 4×）。尚未逐一测定这些兼容参数是否必需。
- `tools/build-xenos.ps1` 使用补丁源码及固定 glslang 子模块构建 GPU，保留参考 Android 运行时的设备函数表布局，补丁新增 `vkCmdCopyImage` 经现有 `vkGetDeviceProcAddr` 获取。GPU SHA-256：`731AB9CAEBCD175C322E909B852849B179B9C659BCADCB290A4DFED22BE40E1E`，6,060,128 字节。当前两库指纹见 `build/android-sdk-current.json`；上表为初始基线。
- 启动中曾两次触发 SDK `PosixThread::set_name` 的 Scudo 重复释放。新增经 ELF 符号定位的虚表保护，将线程命名串行化；后续启动未再复现，仍需长时间稳定性测试。参考 SDK 文件没有被修改。
- Android、SDL、标题 Hook 三层日志确认机身 `Odin Controller`（VID 2020/PID 0111）传递正常。测试通过 `/dev/input/event9` 注入机身手柄事件：Start 进入菜单、A 创建存档及确认选角、方向键从 Bahamut 切到 Krystal、第一关中角色向右移动。ADB `input keyevent KEYCODE_BUTTON_START` 来自虚拟键盘，不能用于验证实体手柄。
- 已显示第一关 Desert 的角色、HUD、3D 场景及动画。截图在 `build/device-tests/systemgpu.png`、`save-result.png`、`character-right.png`、`gameplay.png`、`move-fire.png`（后者仅证明移动，没有确认射击）。首次运行着色器现编，性能尚未测量。
- 已创建 `user_data/B13EBABEBABEBABE/58410A18/00000001/SAVEGAME/savegames.dat` 和 `GAMEPREF/savegames.dat`，均在 Games。最终 APK 覆盖安装并重启后，Start 直接进入主菜单，没有再次出现新建存档询问，截图 `build/device-tests/reloaded-save.png`。没有覆盖旧存档。设备测试配置启用 `hcu_skip_intro = true`；WMV 片头播放需单独验收。
- 关卡加载日志存在一次 `BaseHeap::Release ... not a region start`，以及 `Particle/FREE.csv` 未找到；本次没有阻止进入关卡，原因与后续影响尚未确认。
- 最终开发 APK 已重新安装：`build/gradle/app/outputs/apk/debug/app-debug.apk`，27,348,801 字节。不是全流程可玩性验收。

## 接下来

性能工作已于同日开始，方案复核、simpleperf 证据及原生 Vulkan 后端方向见 [Android 渲染架构复核](android-renderer-assessment.md)。新增栅栏阻塞等待、游戏提交计数、空闲 toast 脱离及基于现有 Android ABI 编译的 Vulkan 呈现管线缓存实现。APK 已覆盖安装，运行时日志确认 cached Vulkan paint pipeline 已接入；阶段性帧率/CPU 数据不代表全流程或实际功耗验收。

1. 继续验证手柄全键位、射击/跳跃、关卡流程、性能及长时间稳定性。
2. 验收 WMV 片头、DLC 角色、离线成就及排行榜；进一步定位 Turnip 黑屏。
3. 补齐专用 Android 运行时，调查关卡加载中的内存释放警告。
4. 虚拟手柄、设置页、宽屏及性能优化留待基础运行验证之后。

本机 D 盘余量较小，构建目录通过 `build` 联接放 E 盘。设备传输前空闲约 7.5 GB，本轮数据占用约 1 GB。
