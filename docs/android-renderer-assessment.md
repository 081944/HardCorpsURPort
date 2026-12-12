# Android 渲染架构复核（2026-12-12）

## 判断

应把 D3D 调用层接管 → 原生 Vulkan 作为能效优化的下一条主线，先完成一帧捕获和重放原型。Alice / MagnaCarta 2 的 Renut 是可复用的基础，不能原封不动切换使用。Xenos 保留为画面对照和可运行回退。

早期方案中“画面简单，所以通用 Xenos 足够”“Renut 是 UE3 专用，投入不划算”的推断证据不足，撤回。静态重编译 CPU 不代表图形已经原生化；当前仍执行客体 D3D 驱动代码、生成 PM4 包，由宿主解析并处理 Xenos EDRAM 所有权/格式/resolve。精灵数量少并不能证明这些成本低。

## 本地两个参考项目

| 路线 | 实际接管位置 | 可复用部分 | 必须适配部分 |
|---|---|---|---|
| 当前 HCU Xenos/Vulkan | GPU 命令流 | 当前画面基准、纹理格式和着色器翻译实现 | Android 驱动、呈现同步、EDRAM/resolve 代价 |
| Alice / MC2 Renut + Plume | D3D Draw / shader / tiling / resource API | Vulkan 后端、队列、资源缓存、XenosRecomp 离线着色器、设备状态解释框架 | HCU 函数映射、参数、设备字段、动态/内联 Draw、着色器和资源生命周期 |
| Rayman Origins 专用 Vulkan renderer | D3D Draw + Clear + Resolve + Present | 精简渲染和逐帧捕获/重放设计、双帧资源、UBO 路径 | 顶点布局、设备字段、纹理与深度/混合/RT 特性覆盖 |

本地证据：

- `D:/Port/AliceMadnessReturnsPort/docs/ANDROID_OPTIMIZATION_PLAN.md`：文档记录 Thor Standard 档复杂场景 60 FPS，CPU/render/GPU 分别约 10.22/5.73/7.55 ms。是另一游戏的项目记录，不是 HCU 基准，也没有等场景 Xenos/Renut 功耗对照。
- `D:/Port/MagnaCartaIIPort/PROJECT_DOCUMENTATION.md`：D3D9 Hook → Plume Vulkan，离线 42,359 shaders，记录村庄 59.9–60 FPS。
- 两者源码 `renut_engine/gpu/d3d/hooks/draw.cpp`、`shader.cpp` 和 `d3d/d3d.h` 表明真正的依赖是 XDK D3D ABI、设备字段、着色器容器；并非只能为 UE3 绘制。

## 联网核查

网页搜索/打开工具本轮未返回可用正文；通过 Git 从公开仓库实际拉取并检查源码，而非依赖搜索摘要。固定版本与路径：

```text
https://github.com/XDanfr/RaymanOriginsRecomp
commit c1bf7b90e95d476e63aa4a0b077905ff6dbde9bd
E:/HardCorpsURPort_build/rayman-renderer-reference
```

其中 `docs/NATIVE_RENDERER.md`、`docs/ANDROID_PERFORMANCE.md`、`docs/D3D_MAP.md` 与 `rex/src/native_capture.cpp`、`tools/native_renderer/vk_renderer.h` 对得上：D3D 层捕获、离线 SPIR-V、直接 Vulkan、保留 null GPU 协议处理。文档报告 Adreno 740 / S23 运行 60 FPS。不能把该结果外推成 HCU 已可达到同等性能。

该源码还说明原生后端也会有严重效率缺陷：自身曾每帧重建 swapchain、单帧 CPU/GPU 串行、WaitMultiple 空转。更换后端不是自动解决功耗，必须测量。

不建议改走 Winlator/D3D12 包装层或为本游戏另起 OpenGL 路线；目前没有取得它们比现有 ARM64 + Vulkan 更优的 HCU 对照证据。暂不引入。

## 已有实测与限制

- `build/device-tests/perf-before.data`：simpleperf，12 秒、89,721 样本、0 丢失。约 20.47% 进程 CPU 时间在 `sub_82556728`、18.49% 在 `sub_82564258`；这是等待相关热点，不是有用的游戏计算。
- 增加游戏 swap 路径计数，独立于主机 `vkQueuePresentKHR` 次数。统计通过条件检查近似 VdSwap 提交，不等于屏幕实际显示/1% low。
- 未修空闲 toast 的旧场景 host presents 约 150/s；旧玩法短窗口约 54 FPS、进程 CPU 194–197%。
- 接入阻塞栅栏等待、空闲 toast 脱离后进程 CPU 下降，但出现玩法约 30 FPS；该中间版本不能称性能提升。后续接入缺失的 Vulkan paint pipeline 缓存修正继续验证。
- 最终本轮 APK（SHA256 `F896A41C8F192FE912FFB8A52F6A3943C33554BD6102C6A66B84D94E158D5685`）覆盖安装；日志确认 `Installed cached Vulkan paint pipeline`。首关开头停留、缓存预热后连续 7 个 5 秒窗口为 53.10–53.34 FPS、进程 CPU 109.1–111.0%，主线程一次 top 采样约 22.2%。呈现缓存修正后未继续停留在 30 FPS，但没有取得帧率提升：与旧短窗口约 54 FPS 基本相当。CPU 数据改善不能换算成 GPU 能效或整机节电比例，也不是严格热状态一致的 benchmark。最新日志 `build/device-tests/perf-presenter.log`，图像 `final-perf.png`。
- `perf-after.data`：10 秒、39,147 样本、0 丢失，音频 `WaitMultiple` 及其 mutex/clock 路径成为显著热点。需要完整可构建 Android runtime，不能只改 GPU 插件解决。
- 设备连接供电，`battery/current_now` 返回 0，KGSL 利用率读数也不可信；没有可报告的瓦数、节能百分比或电池续航提升。
- 同步 shader、兼容 4x MSAA 等配置仍源于黑屏排查；需要独立 A/B，不能把兼容配置当成最终高效配置。

## 原生后端切入成果

新增 `tools/analyze-d3d-candidates.py`，比较 MC2 和 HCU 生成的 PPC 指令注释，输出 `build/device-tests/hcu-d3d-candidates.json`。仅是静态候选，未经 runtime 验证不得用来替换函数。

| 角色 | HCU 候选 | 三指令片段相似度 |
|---|---|---|
| RegisterVertexShader | 0x8254E460 | 1.0000 |
| RegisterPixelShader | 0x8254C8B0 | 1.0000 |
| VertexDeclaration | 0x8254CC90 | 1.0000 |
| SetFVF | 0x8254ABF0 | 0.9848 |
| DrawVertices | 0x82961950 | 0.9055 |
| DrawIndexedVertices | 0x82961D68 | 0.8129 |
| BeginIndexedVertices | 0x82961370 | 0.8723 |

匹配只归一化跳转地址及部分全局高位，不证明参数和字段一致。Clear、Begin/EndTiling、Resolve 分数低，VertexShaderBind 没有可信结果，须逐函数逆向。

## 当前执行状态

2026-12-12 已切到 Android 原生实时 Vulkan，标题、菜单、选角、首关及移动/射击已在真机运行。Xenos 绘制关闭，保留 ring/fence/interrupt/vblank 协议。离线捕获与重放作为定位工具，不再作为切换实时路径的前置门槛。

实时测试已经暴露并促成深度测试、HCU Clear 标志映射、深度 Resolve 和顶点输入格式的修改。当前画面仍有明显问题；下一步先建立 Git 基线，再按 [问题清单](rendering-issues.md) 处理 UI 透明度、颜色与动画，每项独立提交和验证。

性能面板现已读取原生 GPU 时间戳。首关静止场景约 60 FPS、GPU 约 6.2 ms；移动射击截图为 58 FPS。这些只是当前错误画面下的运行记录，不能当作同质量加速倍数或功耗结论。正确性改善后再进行相同场景、分辨率、驱动、性能档和热状态的 Xenos/native 对照。ROM、存档及捕获/缓存继续放机身 Games。
