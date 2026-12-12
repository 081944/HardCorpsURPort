# HCU native Vulkan renderer

`rayman/` comes from XDanfr/RaymanOriginsRecomp commit
`c1bf7b90e95d476e63aa4a0b077905ff6dbde9bd` (`COPYING`, GPL-3.0).
HCU changes are applied locally; reference workspaces remain unchanged.
The Android game defaults to this renderer through `src/hcu/native_backend.cpp`.
The GPU plugin's `null` backend retains ring/fence/event/interrupt processing;
Draw/Clear/Resolve/Present are rendered directly with Vulkan. Set
`hcu_native_renderer = false` in the Games configuration to use Xenos.

Shader translation uses the local Renut XenosRecomp fork and DXC via
`tools/build-native-shaders.ps1 -AllContainers`; the original translator is
retained only as an experimental host tool. `thirdparty/volk` is copied from
the same Rayman reference and retains its embedded MIT license.
Shaders and captures are private game data and belong under `build/` on host
and `Games/HardCorpsUprising/` on device.

## Collect shaders before playing

Use PowerShell 7 from the project root after extracting the base game and DLC
and preparing the project's ReXGlue source. The scanner uses Python with
`xxhash` and `pycryptodome`. The build uses the NDK's `spirv-val`.

```powershell
$ErrorActionPreference = 'Stop'
./tools/build-native-shaders.ps1 -ScanGame
./tools/sync-native-shaders.ps1 -Serial c53b4da -FillMissing
```

`-ScanGame` checks each extracted file against its STFS manifest, reads the
pinned XEX image in memory and saves containers by their runtime XXH3 names.
The inventory under `build/native/shaders/inventory.json` lists source files
and byte offsets. XEX offsets refer to the loaded image. The current base game
and three DLC yield 176 vertex and 1,819 pixel shaders, including Opening.wmv
and the jungle bright pass. The translator needs inline literal constants for
the movie's YUV coefficients. Long post-process variants need registers above r31.

`-AllContainers` rebuilds the existing local collection without scanning.
`-Reports` selects shader pairs from capture reports. Add `-MissingOnly` to
reuse valid SPIR-V after an interrupted build with the same translator and
settings. Rebuild fully after changing the shader ABI or translation settings.

Without `-FillMissing` the sync script only audits the device. It compares
the latest full build's hashes to files directly under `cache/native_renderer/spirv/`
and flags runtime containers outside the build. With `-FillMissing` it copies
only absent files and verifies the hashes. A conflicting file stops sync.
Restart at a convenient point if the running game already cached a missing
module. No game restart is performed by the scripts.

Rebuild and update the full shader set together with the native library for
the UINT vertex layout. Older `BLENDINDICES0` shaders expect floats. The new
ones read `uint4` and convert numerically before indexing the matrix palette.

The performance panel uses timestamps spanning native uploads and game
rendering. Results are read after the existing two-frame resource fence;
query reads add no extra GPU wait. CPU measures the guest main thread's CPU
clock and the full-frame value measures successive game swaps.
