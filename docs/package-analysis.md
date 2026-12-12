# 游戏包分析与阶段 0 校验结果

> 日期：2026-12-12　工具：[stfs_extract.py](../tools/stfs_extract.py)（从上游 `src/stfs.cpp` 移植到 Python）　一键脚本：[prepare_game_data.ps1](../tools/prepare_game_data.ps1)
> 数据位置：`E:\HardCorpsURPort_data\`（D 盘空间不足），仓库中的 `roms\` 是指向它的目录联接，不入库。

## 1. 结论

**本地 `default.xex` 与上游 PC 移植要求的版本逐字节一致**，上游的 codegen 配置、函数边界修正、运行时补丁和地址级 Hook 都可以直接使用。

| 项 | 本地 | 上游要求 | 结果 |
|---|---|---|---|
| 大小 | 12,955,648 | 12,955,648 | ✅ |
| CRC32 | `3DF903B9` | `3DF903B9` | ✅ |
| SHA-256 | `530EDE8ED5271051A2AB19C077A97FB167E4F30B094C292E8F59D37D0D2069DC` | 同左 | ✅（解包时计算一次，`Get-FileHash` 又独立计算一次，结果相同） |
| Title ID / 内容类型 | `58410A18` / `000D0000` | 同左 | ✅ |
| Media ID / 版本 | `3C5663CB` / `0.0.0.3` | 同左 | ✅ |

> [!NOTE]
> 本体 STFS 包文件本身的 SHA-256 是 `8ED02A6A…118670`，和上游记录的 `53DF4058…D9A1DE` 不同。上游说明过"不同来源的包容器可能不一样，以 `default.xex` 为准"。两份包的 Content ID（`76AB6844…02BF6`）相同，解包出的文件数和总字节数也完全一致。

## 2. 包清单

| 包 | 目录 | 大小 | 显示名 | Content ID | 解包后 |
|---|---|---|---|---|---|
| 本体 | `58410A18/000D0000/76AB6844…F658` | 1,036,054,528 | Hard Corps: Uprising | `76AB6844A70515BCCE4BA43C2854DB3A5E602BF6` | 8,345 个文件，1,005,963,779 字节 |
| DLC | `58410A18/00000002/AA928CFD…A058` | 14,696,448 | Harley Daniels(Additional Character) | `AA928CFD0AED7A13DC4BD96128CB4967C8B738A0` | `EndingHD.wmv` + `info.dat` |
| DLC | `58410A18/00000002/B95B88A8…F958` | 10,989,568 | Leviathan | `6695631AE573EDFFACD33A6D32B4D005156AEC1E`（与文件名不同） | `EndingLV.wmv` + `info.dat` |
| DLC | `58410A18/00000002/73168E13…0558` | 14,405,632 | Sayuri(Additional Character) | `73168E136E602ACC9BEBAB434297CF803B03E305` | `EndingHT.wmv` + `info.dat` |
| 不需要 | `58410A18/00009000/*` | — | Avatar 物品 | — | 未解包 |

四个包的格式都是 `LIVE`，license mask 都是 `00000001`，采用只读布局，没有碎片化文件。

### DLC 结构

每个 DLC 包里只有一段角色结局视频，加一个 8 字节的 `info.dat`，内容是 `"CNTD"` 加一个大端 ID：

| 角色 | `info.dat` | 结局视频 |
|---|---|---|
| Harley Daniels | `43 4E 54 44 00 00 10 10` | `EndingHD.wmv` |
| Sayuri | `43 4E 54 44 00 00 10 20` | `EndingHT.wmv` |
| Leviathan | `43 4E 54 44 00 00 10 30` | `EndingLV.wmv` |

角色的模型、贴图和动作数据都在本体包里，DLC 包的作用只是"解锁"。所以 Android 端只要通过 ReXGlue 的 ContentManager 把 DLC 包挂载为 `00000002` 内容即可，游戏会读取 `info.dat` 中的 ID。**DLC 包请按原样保留 STFS 格式部署**（解包结果只用于分析）。

## 3. 本体资源构成

| 目录 | 文件数 | 大小 | 格式 |
|---|---:|---:|---|
| `DataXENON/Object` | 1,117 | 341.8 MiB | Alchemy `.igb`、`.bin` |
| `DataXENON/Gui` | 6,212 | 182.2 MiB | `.bin`、`.pla`、`.pak`（6 种语言） |
| `DataXENON/Movie` | 4 | 161.1 MiB | **WMV（ASF）**：Opening / EndingCommon / EndingBH / EndingCL |
| `DataXENON/Sound` | 17 | 156.9 MiB | **FMOD Ex `FSB4`**（`.bnk` 扩展名） |
| `DataXENON/Level` | 489 | 90.3 MiB | `.igb`、`.csv` |
| `DataXENON/Particle` | 413 | 4.9 MiB | `.csv` |
| `DataXENON/Cockpit` | 48 | 4.7 MiB | `.bin` |
| `DataXENON/Event` | 8 | 2.7 MiB | `.igb` |
| `DataXENON/Network` | 18 | 1.2 MiB | png/jpg |
| `DataXENON/Shader` | 11 | 0.1 MiB | 6 个 VS + 4 个 PS（Xenos 微码）+ `aspShaders.pkg` |
| 根目录 | 3 | 13.3 MiB | `default.xex`、`ArcadeInfo.xml`、`nxeart` |

## 4. 对移植方案的影响

1. **着色器很少**（只有 10 个独立着色器加一个 `aspShaders.pkg`），用 Xenos 后端在运行时翻译，首次卡顿的风险很低，进一步说明这款游戏不需要 Renut 和离线着色器缓存。
2. **过场视频是 WMV**。游戏通过 XDK 的 XMV/WMV 解码路径播放（`.XBMOVIE` 段），需要在 Android 上验证 ReXGlue 的视频解码（SDK 里带了 libavcodec）。如果失败，备选做法是开启"跳过片头"，并单独 Hook 结局视频。
3. **音频是 FMOD Ex**，最终走 XAudio2/XMA 输出，由 ReXGlue 的音频 HLE 处理，需要在实机上确认没有爆音或不同步。
4. Android 端数据目录规划（与移植方案第 4 章一致）：
   ```
   /sdcard/Games/HardCorpsUprising/
   ├── titleid.txt                                   # 58410A18
   ├── game/                                         # = extracted/ 全部内容（约 0.94 GiB）
   └── Content/0000000000000000/58410A18/00000002/   # 3 个 DLC 原始 STFS 包
   ```
