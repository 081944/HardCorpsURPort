# 项目工作规则

- 所有 CLI 和脚本使用 PowerShell 7 (`pwsh`)，禁止 `cmd.exe` 和旧版 `powershell.exe`。
- 每段脚本开头设置 `$ErrorActionPreference = 'Stop'`；原生命令失败须检查退出码。
- 文本读写明确使用 `-Encoding UTF8`。优先 `rg` 搜索、PowerShell 对象管道解析。
- 正则 pattern 使用单引号；不要混用 Bash 的转义语法，不要用 `\"` 转义 PowerShell 字符串。
- 避免多层 `-Command` 引号，保证 `$变量` 不被外层展开。
- ROM、存档、配置、着色器、捕获和运行日志保存在机身 `Games/HardCorpsUprising/`。不要覆盖已有存档。
- 设备序列号 `c53b4da`，ADB 命令显式指定序列号。参考工程只读。
- 当前采用 D3D 调用接管和原生实时 Vulkan；GPU 插件只保留协议处理，不同时运行两套绘制。
- 先在实际游戏中暴露问题再修复。不要将离线重放正确性当作实时后端切换的前提，不增加无必要的防御性封装。
- 问题清单见 `docs/rendering-issues.md`。按照清单逐项修复，每个问题独立提交，写明现场验证结果；静态截图不能验收动画。
- Git 不提交 ROM、生成的游戏代码、捕获、SPIR-V、APK、SDK 或构建产物。当前仓库为本地版本管理，不自动推送到远端。
