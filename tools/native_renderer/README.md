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

Deploy SPIR-V files directly into `cache/native_renderer/spirv/` under that
Games directory. Avoid pushing the directory into itself with ADB, which
creates an extra nested `spirv` directory. Newly registered shader containers
are written to `cache/native_renderer/containers/` for translation on the host.

Let the title idle until Opening.wmv actually plays before collecting containers.
The movie uses `9D7D9F03C1801F8D_vs` and `247180442A9D01BC_ps`; a title-only
capture misses both. Run `tools/build-native-shaders.ps1` for the full local
container set, or use `-Reports` for a targeted test. HCU needs inline literal
constants, including the movie YUV coefficients, not Renut's extra UBO uploads.
Restart the game after refreshing the cache: missing modules are cached too.

Rebuild and update the full shader set together with the native library for
the UINT vertex layout. Older `BLENDINDICES0` shaders expect floats. The new
ones read `uint4` and convert numerically before indexing the matrix palette.

The performance panel uses timestamps spanning native uploads and game
rendering. Results are read after the existing two-frame resource fence;
query reads add no extra GPU wait. CPU measures the guest main thread's CPU
clock and the full-frame value measures successive game swaps.
