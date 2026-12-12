# 《魂斗罗：硬汉部队 起义》（Hard Corps: Uprising）Xbox 360 → Android 原生移植方案

> **目标游戏**：Hard Corps: Uprising（Xbox Live Arcade，Konami / Arc System Works，2011）
> **Title ID**：`58410A18`　**Media ID**：`3C5663CB`　**版本**：`0.0.0.3`
> **本地 ROM**：`E:\roms\Hard Corps\`（本体 XBLA 包 + 3 个角色 DLC）
> **参考工程**：`D:\Port\AliceMadnessReturnsPort`、`D:\Port\MagnaCartaIIPort`
> **上游 PC 移植**：[saulob/hard-corps-uprising-recompiled](https://github.com/saulob/hard-corps-uprising-recompiled)（GPL-2.0，ReXGlue 0.10.0，v0.7.1）
> **拟定包名**：`com.hcu.port`　**目标硬件**：骁龙 8 Gen 2 及以上（Adreno 7xx/8xx），Turnip / 系统 Vulkan
> **文档日期**：2026-12-12

> **实施进度（2026-12-12）**：开发 APK 已生成并安装到 AYN Thor，本体与 3 个 DLC 包已部署到机身 Games。系统 Vulkan 已显示标题、菜单、选角及第一关，Start、方向和 A 键已响应，新建存档已落盘。内置 Turnip 在此设备黑屏，默认关闭；完整 Android 运行时及全流程验收仍未完成。详见 [Android 实施记录](android-progress.md)。ROM、存档、配置、日志和缓存全部保存在 `/sdcard/Games/HardCorpsUprising/`，覆盖下文早期的私有缓存建议。

---

## 0. 结论摘要

> 2026-12-12 性能复核：以下对“画面简单所以 Xenos 足够”“Renut 仅适合 UE3”的早期判断已撤回。后续以 [Android 渲染架构复核](android-renderer-assessment.md) 的源码与真机证据为准，推进 D3D 调用层接管 → 原生 Vulkan 的捕获/重放验证。

1. **网上已经有现成的 PC 静态重编译方案，没有 Android 版。** `saulob/hard-corps-uprising-recompiled` 用 **ReXGlue 0.10.0**（和我们两个参考工程是同一个版本）把这款游戏的 `default.xex` 重编译成了原生 Windows/Linux 程序，已经正式发布（v0.7.1），支持 DLC、离线成就/排行榜、宽屏、高帧率、本地双人。目前查不到任何 Android 原生移植或 APK。
2. **按通用移植指南的说法，"PC 端逆向修通"这个最贵的阶段（约占 80% 工作量）上游已经做完了。** 能直接复用的有：
   - codegen 配置：`hard_corps_uprising_manifest.toml`、`config/overrides.toml`（13 个函数边界修正）、`config/discovered-functions.toml`（122 个间接调用函数）。上游实测**没有未解析的跳转表，没有不支持的指令，不需要 midasm hook**。
   - 运行时补丁：`patches/rexglue-sdk/` 下 57 个补丁，其中"通用 + `.linux`（Vulkan）"这部分可以直接用于 Android。
   - 游戏专属 Hook：离线 Live、成就别名、DLC 规则、跳过片头、作弊、宽屏、内部分辨率、插帧等。
3. **渲染路线和两个参考工程不一样：首选 ReXGlue 自带的 Xenos（Vulkan）后端，不走 Renut。** 原因：
   - 上游在 Xenos 后端（Windows 上是 D3D12，Linux 上是 Vulkan）已经把画面修通，还做了大量 EDRAM/Resolve 方面的性能补丁；
   - 这是一款 720p 的 2D 手绘精灵 + 简单 3D 背景游戏，GPU 负载远低于 UE3 的 Alice/MC2；
   - Renut（`alice-nx` / `renut-base`）是针对 UE3/特定引擎的 D3D9 Hook，HC:U 用的是 Arc System Works 自研引擎，所有 D3D 函数地址和管线都得重新逆向，投入产出不划算。
4. **Android 壳直接复用 Alice/MC2 的工程**（Gradle + CMake + SDL Java 壳 + AdrenoTools + 启动器/虚拟手柄/驱动切换），去掉 UE3 专属模块，接入上游的游戏专属代码。
5. **预估周期**：顺利的话 **2–4 周**出可玩的 APK（关卡全通、DLC 可用、60 FPS）。最大的不确定因素是**给 Android 构建带上游补丁的 ReXGlue 运行时**，以及 ARM64 弱内存序 / Turnip 驱动带来的未知问题。

---

## 1. 现成方案调研

### 1.1 搜索结果

| 方案 | 平台 | 状态 | 对本项目的价值 |
|---|---|---|---|
| **saulob/hard-corps-uprising-recompiled** | Windows（D3D12）/ Linux、Steam Deck（Vulkan，实验性） | 已发布 v0.7.1，最后推送 2026-10-26，96★ | **核心参考**：codegen 配置、运行时补丁、游戏 Hook 全部可复用 |
| Xenia Canary（PC 模拟器） | PC | 标记为 Playable，早期版本在第 2 关 Boss 有崩溃报告 | 只作画面对照基准 |
| Android 上的 Xenia 系模拟器 / Winlator 跑 PC 版 | Android | 能跑但性能和稳定性差（Winlator 要经过 x86→ARM 翻译加 D3D12→Vulkan 翻译） | 不采用 |
| PS3 版 + Android PS3 模拟器 | Android | 本游戏也有 PS3 版，但移动端 PS3 模拟还很不成熟 | 不采用 |
| 现成的 Android 原生 APK | — | **不存在**（网上号称有 APK 的大多不可信） | — |

### 1.2 上游 PC 工程关键数据（摘自其 `docs/rexglue-feasibility.md`、`docs/first-boot.md`）

| 项 | 值 |
|---|---|
| ReXGlue | v0.10.0（tag `v0.10.0`，commit `f5337cdc947ff6d4c4196737e2c807a48f2a1fc2`） |
| `default.xex` | 12,955,648 字节，CRC32 `3DF903B9`，SHA-256 `530EDE8ED5271051A2AB19C077A97FB167E4F30B094C292E8F59D37D0D2069DC` |
| 镜像 | base `0x82000000`，size `0xD00000`，入口 `0x82571AD0`（`xstart`） |
| 重编译函数 | 28,511 个（含导入 thunk 共 28,717 个映射）；`.pdata` 19,353/19,353 全覆盖 |
| 跳转表 | 477 个全部生成为 `switch`，**未解析 0 个** |
| 不支持的指令 / 解码失败 | 0 |
| 生成代码 | 271 个文件（135 个 `.cpp`），约 4.93M 行，约 144 MB；codegen 耗时约 17 秒 |
| 运行时修正 | 13 个手工 `[functions]` 边界 + 122 个扫描器自动发现的间接调用函数 |
| GPU | `gpu_plugin = "xenos"`，着色器由插件在运行时翻译，**没有离线着色器构建步骤** |
| 运行时 cvar | `license_mask = 1`（正式版授权，SDK 默认 0 = 试玩版） |
| 已知 SDK 风险 | 宿主线程回调中 FPSCR/MXCSR 初始化问题；`builddate.bin` 打开失败（不影响运行） |

> [!NOTE]
> 上游**不提交生成代码**（`generated/` 由玩家自己的 xex 生成），参考工程 Alice/MC2 则把 `generated/android/` 提交进了仓库。本项目沿用参考工程的做法：生成代码入库（私有仓库），保证多台机器构建一致。

### 1.3 上游代码在 Android 上的复用评估

上游 `src/` 约 90 个文件，按 Android 是否可用分类如下：

| 类别 | 文件 | Android 处理方式 |
|---|---|---|
| **直接复用（游戏逻辑 Hook）** | `live_fix.*`、`live_stats.*`、`local_stats.*`、`achievement_alias.*`、`achievement_list.h`、`marketplace_rules.h`、`skip_intro.*`、`title_start.*`、`stage_scene.h`、`cheats.*`、`player_names.h`、`user_display_name.h`、`guest_functions.*`、`guest_memory.h` | 原样编进 `libhcu.so` |
| **复用（画面/帧率）** | `aspect_ratio.h`、`aspect_render.cpp`、`internal_render_scale.h`、`multisampling.h`、`simulation_pacer.h`、`visual_interpolation.h`、`game_delta_clock.*`、`frame_limiter.*`、`frame_schedule.cpp`、`frame_wait.cpp`、`gpu_fence_wait.cpp`、`frame_counter.*` | 复用，参数由 Android 启动器下发 |
| **复用（数据安装）** | `stfs.*`、`game_files.*` | 用来在 Android 端解析 STFS（LIVE）包并校验 `default.xex`；也可以在 PC 端预先解包 |
| **改写** | `settings.*`、`user_data.*`、`log_path.*`、`session_log.*`、`diagnostics.*`、`hard_corps_uprising_app.h` | 换成 Android 路径（`/sdcard/Games/...` 或应用私有目录），和 `alice_app.h` 合并成 `hcu_app.h` |
| **丢弃** | `launcher*`（TRG ImGui 启动器）、`updater/*`、`window_host.*`、`window_placement.h`、`graphics_adapters.*`、`dpi.h`、`keybinds.h`、`crash_report.*`（Windows SEH）、`platform.cpp`（Win/Linux 平台层）、`relaunch_command.h` | 由 Android Java 启动器和 Alice 壳代替 |
| **可选** | `cheat_menu.*`、`achievements_overlay.*`、`imgui_gamepad.*` | ImGui 浮层在 Android 上能用，触屏交互需要适配，放到后期 |

> [!WARNING]
> **许可证**：上游原创代码是 **GPL-2.0-only**。本项目只要引入其源码或补丁，派生部分就得遵守 GPL-2.0（对外分发 APK 时必须提供对应源码）。ReXGlue 是 BSD-3，SDL 是 zlib，AdrenoTools 是 BSD-2。仅供自用时没有分发问题，但仍建议在仓库里保留许可证说明。

---

## 2. 参考工程对比与差异

| 维度 | Alice: Madness Returns | MagnaCarta 2 | **Hard Corps: Uprising（本项目）** |
|---|---|---|---|
| 引擎 | UE3 | UE3 v446 | Arc System Works 自研 2D/2.5D 引擎 |
| 发行形式 | 光盘 | 双光盘 | **XBLA STFS（LIVE）包**，约 1.03 GB |
| PC 前期工作 | 自行完成 | 自行完成 | **上游已完成** |
| CPU 重编译 | ReXGlue 0.10 | ReXGlue 0.10 + `patch_codegen_labels.py` | ReXGlue 0.10 + 上游 `overrides.toml` / `discovered-functions.toml` |
| 渲染 | Renut + 离线 XenosRecomp 着色器缓存（约 2.3 万个） | Renut + 离线着色器缓存（约 4.2 万个） | **Xenos Vulkan 后端（运行时翻译着色器）+ 上游 Vulkan 性能补丁** |
| GPU 驱动 | AdrenoTools 加载 Turnip | Turnip / 系统 Vulkan 自动切换 | 同 MC2 |
| DLC | — | `XamContentCreateEx` 同步化 Hook | 3 个角色 DLC（类型 `00000002`），上游已有 DLC 规则 |
| 游戏专属模块 | 换装、流送、XMA 防护 | 换盘、DLC | 离线 Live、成就、宽屏、插帧、作弊 |

**从参考工程沿用**：Android 工程骨架、`LauncherActivity` / `MainActivity` / `VirtualGamepadView` / 配置类、`alice_driver`（AdrenoTools）、`alice_affinity`（大小核绑定）、`alice_input`、`rex_app.cpp`、`alice_main_android.cpp` 的 cvar 装配、日志/故障诊断、FPS 测量脚本、版本管理约定。

**不沿用**：`alice_renut.cmake` 及整个 Renut/XenosRecomp/着色器缓存链路、`alice_wardrobe`、`alice_streaming`、`alice_xma_guard`、`mc2_multidisc_dlc`（换盘部分）。

---

## 3. 总体架构

```mermaid
flowchart TD
    PKG["XBLA STFS 包 58410A18/000D0000"] -->|"stfs 解包 + SHA-256 校验"| XEX["default.xex + 游戏资源约 1GB"]
    DLC["3 个 DLC STFS 包 (00000002)"] -->|"安装到 Content 目录"| CONTENT["Content/0000000000000000/58410A18/00000002/"]
    XEX -->|"rexglue codegen 0.10.0 + 上游 overrides"| CPP["generated/android/*.cpp"]
    CPP -->|"NDK r29 ARM64 -O3"| SO["libhcu.so"]
    HOOKS["上游游戏 Hook: 离线 Live / 成就 / 宽屏 / 插帧 / 跳过片头"] --> SO
    SO --> RT["librexruntime.so (打过上游补丁)"]
    SO --> GPU["librexgpu-xenos.so (打过 Vulkan 补丁)"]
    GPU -->|"Vulkan"| DRV["AdrenoTools: Turnip / 系统驱动"]
    RT -->|"SDL3 音频/输入"| AND["Android: OpenSL/AAudio, 手柄, 触屏"]
    SHELL["Java 壳: Launcher / Main / VirtualGamepad"] --> SO
```

### 3.1 拟定目录结构（`d:\Port\HardCorpsURPort`）

| 路径 | 说明 | 入库 |
|---|---|---|
| `hcu_android_manifest.toml` | ReXGlue codegen 清单（基于上游，输出到 `generated/android`） | ✅ |
| `config/overrides.toml`、`config/discovered-functions.toml` | 从上游同步的函数边界修正 | ✅ |
| `config/hcu.toml` | 运行时 cvar 默认值（`license_mask=1`、`gpu_plugin="xenos"` 等） | ✅ |
| `generated/android/` | 生成的 C++（约 144 MB） | ✅（同参考工程，`codegen.d` 忽略） |
| `src/hcu/` | 从上游移植的游戏 Hook（标注 GPL-2.0 来源与 commit） | ✅ |
| `patches/rexglue-sdk/` | 上游补丁 + 本项目新增的 `.android.patch` | ✅ |
| `android/` | Gradle 工程（从 Alice 复制后改名为 `com.hcu.port`） | ✅ |
| `third_party/libadrenotools/` | 同参考工程 | ✅ |
| `third_party/rexglue-sdk-src/` | ReXGlue v0.10.0 源码（用于构建打过补丁的 Android 运行时） | ❌（脚本拉取） |
| `third_party/rexglue-android-arm64/` | 打过补丁的 Android ARM64 SDK 产物 | ❌ |
| `third_party/rexglue-0.10-cli/` | codegen CLI（可从参考工程复制） | ❌ |
| `tools/` | 解包、codegen、运行时构建、同步上游、FPS 测量等脚本 | ✅ |
| `roms/`、`assets/`、`out/`、`build/` | 游戏数据和构建产物 | ❌ |
| `docs/` | 本文档、调试记录、稳定性报告 | ✅ |

---

## 4. 分阶段实施计划

```mermaid
flowchart LR
    P0["阶段 0: 数据准备与校验"] --> P1["阶段 1: 打补丁的 ReXGlue Android 运行时"]
    P1 --> P2["阶段 2: codegen + Android 壳 + 首次启动"]
    P2 --> P3["阶段 3: 游戏 Hook / DLC / 输入"]
    P3 --> P4["阶段 4: 性能与体验打磨"]
    P4 -.->|"仅在 Xenos 后端无法满足时"| P5["备选: Renut 渲染器"]
```

### 阶段 0：数据准备与校验（约 0.5 天）✅ 已完成（2026-12-12）

> [!NOTE]
> **结果**：`default.xex` 的 SHA-256 与上游一致（`530EDE8E…069DC`），上游配置和 Hook 可以直接使用。详细结果见 [package-analysis.md](package-analysis.md)。数据放在 `E:\HardCorpsURPort_data\`（D 盘空间不足），仓库里的 `roms\` 是指向它的目录联接。工具：`tools/stfs_extract.py`、`tools/prepare_game_data.ps1`。
> 新发现：过场视频是 **WMV**，音频是 **FMOD Ex FSB4**，只有 10 个着色器；DLC 包里只有结局视频和 `info.dat`（`CNTD` + ID），作用只是解锁。

1. 解压 `E:\roms\Hard Corps\*.7z` 到 `roms/`：
   - 本体：`58410A18\000D0000\76AB6844A70515BCCE4BA43C2854DB3A5E602BF658`（1,036,054,528 字节，STFS LIVE 包）
   - DLC：Harley Daniels `AA928CFD…`、Leviathan `B95B88A8…`、Sayuri `73168E13…`（都在 `00000002` 目录下）
   - `58410A18 (Addon)` 那个包里是 `00009000` 类型（Avatar 物品），**不需要**。
2. STFS 解包，得到 `roms/extracted/default.xex` 和资源文件。可选工具：
   - 首选：把上游的 `stfs.cpp` + `game_files.cpp` 编成一个 PC 命令行小工具 `tools/hcu_extract`（同时完成 Title ID / 内容类型 / SHA-256 校验）；
   - 备选：Velocity、wxPirs、py360 等现成 STFS 工具。
3. **校验 `default.xex` 的 SHA-256 是否等于 `530EDE8E…069DC`。** 如果不一致（版本不同），上游的地址级 Hook 和 overrides 全部失效，需要重新评估。
4. 记录资源目录结构和视频/音频格式（XMA，以及过场视频是 WMV 还是 Bink），写进 `docs/package-analysis.md`（可对照上游同名文档）。

### 阶段 1：构建打过补丁的 ReXGlue Android 运行时（约 3–5 天，**关键路径**）

参考工程用的 `third_party/rexglue-android-arm64/` 是**未打补丁**的预编译版（`librexruntimerd.so`、`librexgpu-xenosrd.so`）。上游的游戏代码依赖部分补丁带来的行为或接口（例如 `0036-internal-render-scale`、`0057-local-user-display-names`、`0047-input-activity-callback`、`0033-stop-title-threads`），所以需要：

1. 拉取 `rexglue-sdk` v0.10.0（`f5337cdc`），用 NDK `29.0.14206865` 加 CMake 交叉编译出 `android-arm64` 产物，先验证**不打补丁**时能和参考工程的预编译版对齐（ABI 和导出符号一致）。
2. 按顺序应用上游补丁，选取规则：

   | 补丁类型 | 处理 |
   |---|---|
   | `NNNN-*.patch`（通用，约 25 个） | **全部应用**（GPU 等待/提交、渲染目标传输、EDRAM 脏块、guest fence 唤醒、无锁时钟、内部分辨率、本地用户名等） |
   | `NNNN-*.linux.patch`（Vulkan/POSIX，约 12 个） | **逐个应用并验证**：`0016` Vulkan 提交/遮挡、`0017` Vulkan RT 传输、`0018` EDRAM、`0019`/`0021` POSIX 等待、`0024`/`0032` Vulkan resolve、`0034` SPIR-V 纹理指数修正（**修复亮度/辉光，必须应用**）、`0035` swapchain 管线缓存、`0038` Vulkan 内部分辨率。`0046` SDL 视频错误提示可以跳过 |
   | `NNNN-*.windows.patch` | 不应用 |
   | 新增 `NNNN-*.android.patch` | Android 专属修正（见下文） |

3. 可能需要新增的 Android 补丁：
   - `.linux.patch` 里如果用了 `__linux__` 宏判断，需要确认 `__ANDROID__` 也会走到（Bionic 一般能兼容 futex / `clock_nanosleep`，但 `pthread_cancel` 等在 Android 上没有）；
   - Vulkan 设备选择补丁 `0026` 在 AdrenoTools 注入驱动的场景下要保证不排除 Turnip；
   - 交换链 present mode 和 Alice 已有的 `vulkan_allow_present_mode_*` cvar 保持一致。
4. 写 `tools/build-rexglue-android.ps1`：拉源码 → 打补丁 → NDK 构建 → 输出到 `third_party/rexglue-android-arm64/` → 计算补丁指纹（模仿上游的 `rexruntime-patch.ps1` 指纹机制，防止误用未打补丁的 so）。

> [!TIP]
> **降级路径**：如果阶段 1 卡住，可以先用参考工程**未打补丁**的预编译 SDK 跑通阶段 2（只带不依赖补丁的 Hook）。这样能确认 codegen 和 Android 壳没问题，然后再回来补运行时。代价是性能偏低，宽屏/内部分辨率暂时不能用。

### 阶段 2：codegen + Android 壳 + 首次启动（约 3–5 天）

1. **codegen**
   - 以上游 manifest 为模板，生成 `hcu_android_manifest.toml`：`game_root = "roms/extracted"`，`out_directory_path = "generated/android"`，`includes = ["config/overrides.toml", "config/discovered-functions.toml"]`。
   - 可以对照 Alice/MC2 打开寄存器局部化选项（`ctr_as_local`、`xer_as_local`、`reserved_as_local`、`cr_as_local`、`non_volatile_as_local`）以提升 ARM64 性能。**但要先用上游默认配置跑通，再单独 A/B 测试这些选项**，避免把 codegen 选项问题和移植问题混在一起。
   - 运行 `rexglue codegen`，检查日志里的 Analysis errors 和 Unresolved 是否都是 0（和上游一致）。
2. **Android 壳**（从 Alice 复制）
   - 包名 `com.alice.port` → `com.hcu.port`，库名 `alice` → `hcu`，Title ID 改为 `58410A18`；
   - `CMakeLists.txt`：去掉 `ALICE_RENUT`、`alice_streaming/wardrobe/xma_guard`，`alice_recomp` 改名为 `hcu_recomp`，保留 `-march=armv8.2-a+lse+rcpc+dotprod+fp16+i8mm+bf16`、`-O3`、`max-page-size=16384`、`ALICE_RECOMP_OBJECT_DIR`（目标文件复用）机制；
   - `jniLibs/arm64-v8a/` 放阶段 1 产出的 `librexruntime*.so`、`librexgpu-xenos*.so`；
   - `hcu_main_android.cpp`：装配 cvar——`gpu_plugin=xenos`、`license_mask=1`、`video_mode_width/height`（按宽高比设置，见阶段 4）、`vsync`、`resolution_scale`、`anisotropic_override`、`vulkan_allow_present_mode_*`、`async_shader_compilation`、`vulkan_pipeline_creation_threads`，删掉所有 `renut_*` / `alice_*` / `banjo_*` cvar。
3. **数据目录**（沿用 Alice 的扫描逻辑）
   ```
   /sdcard/Games/HardCorpsUprising/
   ├── titleid.txt            # 58410A18
   ├── game/                  # 解包后的 default.xex + 资源
   ├── Content/0000000000000000/58410A18/00000002/   # DLC 包（原样 STFS）
   ├── user_data/             # 存档、settings.toml、58410A18/live/stats.toml
   ├── cache/                 # Vulkan / Mesa 缓存（按用户要求保留在机身 Games）
   └── logs/
   ```
   启动器检查 `game/default.xex`，并可以选择计算 SHA-256（只在首次运行时算并缓存结果）。
4. **首次启动目标**：KONAMI logo → 片头 → 标题画面。预期问题和对策：
   - 出现新的 "Call to invalid or unregistered function"：用上游的 `tools/find-missing-functions.py` 扫描后补到 `overrides.toml`（上游已经修过 135 处，理论上不会再有，但如果改了 codegen 选项可能会冒出新的）；
   - FPSCR/浮点异常：参考上游 `docs/rexglue-reference/13-crash-hardening-threading-memory.md`；
   - 黑屏、Vulkan 初始化失败：先切换系统驱动和 Turnip 对比，再看 `0034`/`0026` 补丁有没有生效。

### 阶段 3：游戏 Hook、DLC 与输入（约 3–5 天）

1. **接入上游游戏 Hook**（`src/hcu/`）：离线 Live（`live_fix`/`live_stats`/`local_stats`）、成就别名、`marketplace_rules`、跳过片头、标题启动、玩家名。逐个启用，每接入一个都回归测试"标题画面 → 选角 → 第 1 关"。
2. **DLC**：3 个角色 DLC 按上游规则安装（只接受 Title ID `58410A18`、内容类型 `00000002`）。
   - 如果遇到 MC2 那样的 `XamContentCreateEx` 异步完成崩溃，直接套用 MC2 的同步化 Hook 思路；
   - 启动器加一个"DLC 状态"面板（已安装/未安装），参考上游 DLC 页面。
3. **输入**
   - 蓝牙/USB 手柄：SDL3 原生映射，**本地双人**需要两个手柄（上游已验证双人可用）；
   - 虚拟手柄：参考 `VirtualGamepadView`，针对横版射击重新布局——左侧 D-pad/摇杆，右侧射击、跳跃、冲刺、切换武器，肩键（定位/锁定、反射等），具体键位以游戏内操作说明为准；支持连发键（可选，或者用上游的 Rapid Fire 作弊代替）；
   - 保留 Alice 已有的 AB/XY 互换、扳机重映射、震动开关、虚拟按键模式（自动/常开/关闭）。
4. **作弊**（可选）：把上游 `cheats.*` 的开关放进启动器设置页，游戏中通过暂停菜单切换。

### 阶段 4：性能与体验打磨（约 1 周）

1. **宽屏**：手机屏幕多为 19.5:9–20:9。上游支持原生 21:9（场景两侧显示更多内容，不是拉伸），启动器提供"16:9 原版 / 21:9 宽屏 / 自动按屏幕选择"三档。注意上游说明中提到菜单和视频只按 16:9 设计。
2. **分辨率**：输出分辨率（1x=720p / 1.5x / 2x）加上内部渲染比例（100% / 75% / 50%），给发热和低功耗场景留出调节余地。
3. **帧率**：默认 60（游戏逻辑固定 60 Hz）。对 120 Hz 屏幕可以试用上游的插帧（90/120 档位），作为实验性选项，并评估功耗。
4. **线程绑定**：沿用 `alice_affinity`——guest 主线程绑大核（X3/X4），GPU 命令线程和音频线程绑中核。
5. **Vulkan 管线缓存**：按用户要求放到 `/sdcard/Games/HardCorpsUprising/cache/`，实机评估 FUSE I/O 的影响，不自动迁入应用私有目录。
6. **实测指标**：用 `tools/measure_android_fps.ps1` 采集第 1、2 关和 Boss 战的帧时间；目标是 8 Gen 2 + Turnip 在 1x/100% 下稳定 60 FPS。

### 备选阶段 5：Renut 渲染器（只在必要时做）

触发条件：Xenos 后端在 8 Gen 2 上**达不到 60 FPS**，或者存在**改补丁也修不好**的画面错误。
代价：需要逆向 HC:U 引擎的 D3D9 包装函数地址（Draw / SetShader / Tiling / Resolve 等），用 XenosRecomp 离线编译全部着色器，并把 `renut-base` 适配到这个 2D 引擎上。工作量估计 **3–6 周**。按游戏规模来看，大概率不需要走到这一步。

---

## 5. 风险清单

| 风险 | 可能性 | 影响 | 对策 |
|---|---|---|---|
| 本地 `default.xex` 和上游版本不一致 | 低（XBLA 只有一个版本 `0.0.0.3`） | 高 | 阶段 0 先校验 SHA-256 |
| 上游 `.linux` Vulkan 补丁在 Android/Bionic 上编译或运行异常 | 中 | 中 | 逐个应用，每个补丁单独提交；先用未打补丁的版本跑通 |
| ARM64 弱内存序暴露竞态（Alice 曾因丢失 `lwsync` 卡死） | 中 | 高 | 用上游 `0009-guest-fence-wake`、`0039-lock-free-guest-clock` 作为起点；卡死时用日志 + 线程栈定位，再针对性补 `dmb ish` |
| Turnip 在 Adreno 8xx 上的兼容性 | 中 | 中 | 同 MC2：8 Elite 及以上默认用系统 Vulkan，8 Gen 2/3 默认用 Turnip，可手动切换 |
| Xenos 后端运行时翻译着色器导致首次卡顿 | 中 | 低 | 开启异步着色器编译，持久化管线缓存；2D 游戏着色器数量少 |
| XMA 音频 / 过场视频异常 | 低–中 | 中 | ReXGlue 自带 libavcodec；阶段 0 先确认视频格式 |
| 内存写保护（mprotect + SIGSEGV）与厂商内核兼容性 | 低 | 高 | 沿用参考工程的信号处理和故障诊断（`last_fault.txt`） |
| GPL-2.0 合规 | — | 分发时 | 保留许可证；对外发布时同时提供源码 |

---

## 6. 里程碑与验收标准

| 里程碑 | 验收标准 | 预估 |
|---|---|---|
| M0 数据就绪 | `default.xex` 的 SHA-256 与上游一致；资源与 DLC 解包完成 | 第 1 天 |
| M1 运行时就绪 | 打过补丁的 `librexruntime.so` / `librexgpu-xenos.so` 构建成功，补丁指纹可校验 | 第 1 周 |
| M2 首帧 | Android 真机显示 KONAMI logo | 第 1–2 周 |
| M3 可玩 | 标题画面 → 选角 → 通关第 1 关，有声音、手柄可用 | 第 2 周 |
| M4 完整 | 全关卡通关；DLC 角色可选；存档、成就、排行榜离线可用；虚拟手柄可用 | 第 3 周 |
| M5 打磨 | 8 Gen 2 + Turnip 稳定 60 FPS；宽屏/分辨率选项；8 Elite 系统驱动回归通过 | 第 4 周 |

---

## 7. 环境与工具清单

- Windows 10/11；JDK 17；Android SDK（compileSdk 34）；NDK `29.0.14206865`；CMake `3.31.6`；Gradle 8.7（wrapper）
- Visual Studio 2022（clang-cl / Ninja），用于 PC 端的 STFS 解包工具和 codegen
- ReXGlue 0.10 CLI（可从 `D:\Port\AliceMadnessReturnsPort\third_party\rexglue-0.10-cli` 复制）
- Python 3.9+（运行上游的 `find-missing-functions.py`）
- Git；7-Zip
- 测试机：骁龙 8 Gen 2（主基线，Turnip）、骁龙 8 Elite / 8 Elite Gen 5（系统 Vulkan 回归）
- 调试：`adb logcat`、`run-as com.hcu.port`、RenderDoc（Android Vulkan）、`measure_android_fps.ps1`

---

## 8. 下一步行动

1. ~~解压 ROM，完成 STFS 解包和 SHA-256 校验（阶段 0）。~~ ✅
2. 克隆上游仓库到 `third_party/hcu-upstream/`（固定 commit，作为只读参考），同步 `config/` 和 `patches/`。
3. 编写 `tools/build-rexglue-android.ps1`，先构建**未打补丁**的 Android 运行时，和参考工程的预编译版做对照。
4. 复制 Alice 的 Android 工程骨架，完成改名和裁剪，跑通 codegen 和首次编译。

---

## 附录 A：参考链接

- 上游 PC 移植：https://github.com/saulob/hard-corps-uprising-recompiled
  - `docs/rexglue-feasibility.md`、`docs/first-boot.md`、`docs/rexglue-runtime-patch.md`、`docs/offline-live.md`、`docs/rexglue-reference/*`（其中第 19 篇是跨项目移植指南）
- ReXGlue SDK：https://github.com/rexglue/rexglue-sdk
- TRG Launcher（上游启动器，Android 不用）：https://github.com/TekRantGaming/trg-launcher
- 同类 XBLA 重编译参考：https://github.com/TekRantGaming/earthworm-jim-hd-recompiled
- libadrenotools：https://github.com/bylaws/libadrenotools
- 本地参考：`D:\Port\AliceMadnessReturnsPort\README.md`、`docs/Xbox360_Android_Porting_Guide.md`、`docs/ANDROID_DEBUG_AND_STABILITY_REPORT.md`；`D:\Port\MagnaCartaIIPort\PROJECT_DOCUMENTATION.md`
