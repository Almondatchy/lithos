# Lithos — LLM Engineering & Handoff Guide

This document gives any LLM or engineer everything needed to safely understand, modify, audit, and build **Lithos** without breaking backend parity, GPU limits, or simulation invariants.

---

## 1. Repository Layout

- `lithos/` — Native C++20 / SDL3 planetary tectonics, climate, hydrology & deep-time sandbox.
  - `lithos/CMakeLists.txt` — Primary CMake build (compiles 20 SPIR-V shaders when `LITHOS_ENABLE_VULKAN=ON`, builds `lithos` or Android `libmain.so`, optional `geodesic_verify` test when `LITHOS_BUILD_TESTS=ON`).
  - `lithos/src/main.cpp` — App loop, input/camera, HUD wiring, snapshot save/load, `RIFT` / `RIFT LAB` mode toggle, Cross-Section drawer toggle (`slice_open`).
  - `lithos/src/core/` — Shared types & CPU/GPU-independent systems:
    - `Types.hpp` — **Source of truth** for `kMaxPlates = 32`, `GpuPlate`, `GpuSliceColumn` (64 B), `SimUniforms` (128 B), `WorldRenderUniforms` (208 B), `SliceRenderUniforms`, `ClimateParams`, `CursorTelemetry`, `PlanetVitals`.
    - `ISandboxBackend.hpp` / `BackendFactory.cpp` — 3-tier backend abstraction (`Vulkan -> OpenGL 4.3 -> CPU`).
    - `GeodesicMesh.{hpp,cpp}` — Goldberg hex-pentagon dual sphere mesh (`12` pentagons + hexagons, `N = 10*F^2 + 2`) with baked neighbor, tangent, area, and UV lookup LUTs.
    - `GeodesicSim.{hpp,cpp}` — Standalone polar-singularity-free geodesic simulation (Hadean cooling, 8 drifting volcanic hotspots, auto plate breakaway, Barnes Priority-Flood lakes above & below sea level, evaporites, glacio-eustatic sea level & viscoelastic rebound).
    - `Config.{hpp,cpp}`, `Snapshot.{hpp,cpp}`, `WorldBlueprint.{hpp,cpp}`, `EarthPresets.{hpp,cpp}`, `Camera.hpp`, `FontAtlas.hpp`, `FrameProfiler.hpp`, `HalfFloat.hpp`.
  - `lithos/src/gpu/` — Hardware backends:
    - `VulkanBackend.{hpp,cpp}`, `GpuContext.{hpp,cpp}`, `Simulation.{hpp,cpp}`, `Renderer.{hpp,cpp}` — Tier 1 SDL3 GPU / Vulkan SPIR-V backend (reads `lithos/shaders/*.spv`).
    - `GlBackend.{hpp,cpp}`, `GlLoader.{hpp,cpp}`, `GlShaders.hpp` — Tier 2 OpenGL 4.3 Core Compute backend (zero external GL loader; embedded GLSL strings).
  - `lithos/src/cpu/CpuBackend.{hpp,cpp}` — Tier 3 multithreaded CPU backend (also powers Android Lite).
  - `lithos/src/ui/` — `Hud.{hpp,cpp}` and `BlueprintEditor.{hpp,cpp}` (zero external UI dependencies).
  - `lithos/shaders/` — 20 Vulkan GLSL 450 source files (`.comp`, `.vert`, `.frag`).
  - `lithos/tests/geodesic_verify.cpp` — Headless high-resolution logic & collapse verification test.
- `android/` — Android Lite Gradle + NDK project (`-DLITHOS_ANDROID_LITE=ON -DLITHOS_ENABLE_VULKAN=OFF`).
- `cmake/` — Cross-compilation toolchains (e.g. `mingw-w64-x86_64.cmake`).
- `CMakeLists.txt` (root) — Thin wrapper forwarding into `add_subdirectory(lithos)`.
- `Makefile` — Linux convenience wrapper (`make`, `make debug`, `make asan`, `make fetch-sdl3`, `make win-mingw`, `make run`).
- `src/` — Lightweight React/Tailwind web project overview & build manual (kept in sync with native changes; compiled by `npm run build` / `tsc --noEmit`).

---

## 2. Hard Invariants (Do NOT Break)

1. **Exact Struct Layouts (`lithos/src/core/Types.hpp`)**
   - `SimUniforms`: **128 bytes** (`static_assert(sizeof(SimUniforms) == 128)`), aligned to 16 bytes = 8 × `vec4`:
     - `gridInfo` (`uvec4`): `gridW`, `gridH`, `numPlates`, `seed`
     - `timeInfo` (`vec4`): `dtGeo`, `dtWeather`, `timeMa`, `seasonPhase`
     - `climate0` (`vec4`): `axialTiltRad`, `solarLuminosity`, `greenhouseCO2`, `seaLevelOffset`
     - `climate1` (`vec4`): `erosionRate`, `tectonicScale`, `simTimeSec`, `frameIndex`
     - `brush0` (`vec4`): `brushU`, `brushV`, `brushRadius`, `brushStrength`
     - `brush1` (`vec4`): `brushTool` (uint bits), `brushActive` (uint bits), `brushDeltaU`, `brushDeltaV`
     - `sliceInfo` (`vec4`): `sliceStartU`, `sliceStartV`, `sliceEndU`, `sliceEndV`
     - `extra` (`vec4`): `shiftHeld`, `autoDisasters`, `disasterSeed`, `isGlobe`
   - `WorldRenderUniforms`: **208 bytes** (`static_assert`). Note `lensW0`, `lensW1`, `lensW2`, `globeRight`, `globeUp`, `globeFwd` are `std::array<float, 4>`.
   - `GpuSliceColumn`: **64 bytes** (`static_assert`).
   - `kMaxPlates = 32` — both GPU backends pre-allocate a 32-plate SSBO/buffer. Never grow beyond `kMaxPlates`.

2. **Zero-VRAM Plate-Breakaway Packing (`0xB17E0001u`)**
   - Inside `Simulation::stepGeoPass` and `GlBackend::stepGeoPass`, automatic plate splitting reuses `stepU` (only when `dtGeo > 1e-6f` so `province_rift`'s `dtGeo <= 0.00001` brush guard ignores it):
     - `stepU.brushU`, `stepU.brushV` → parent seed `(u, v)` (`u.brush0.xy`)
     - `stepU.brushRadius`, `stepU.brushStrength` → fracture normal `(nU, nV)` (`u.brush0.zw`)
     - `stepU.brushTool` → `parentPid` (`floatBitsToUint(u.brush1.x)`)
     - `stepU.brushActive` → `0xB17E0001u` (`floatBitsToUint(u.brush1.y)`)
     - `stepU.brushDeltaU` → bit-cast `childPid` via `std::memcpy` (`floatBitsToUint(u.brush1.z)`)
     - `stepU.brushDeltaV` → deterministic seed float (`u.brush1.w`)
   - **Important**: Always assign `ch.velU`/`ch.velV` *before* mutating `plates_[parentPid].velU`/`velV` because `const GpuPlate& par = plates_[parentPid]` aliases the parent entry!
   - Always pass `&stepU` (not `&uniforms`) to `pipePlateHeal_` in `Simulation.cpp` so the incremented `numPlates_` is preserved during the split tick.

3. **OpenGL 4.3 Image Slot Limit (`<= 8` per compute shader)**
   - Minimum guaranteed `GL_MAX_IMAGE_UNITS` on GL 4.3 drivers (Mesa/NVIDIA) is **8**.
   - Every compute shader string in `lithos/src/gpu/GlShaders.hpp` **must** declare `<= 8` `image2D` bindings. When a pass needs extra read-only textures, bind them as `sampler2D` and read with `texelFetch(...)` (e.g. `texCrust` in `kHydroComp` — never `imageLoad(inCrust, ...)`).

4. **Strict 3-Backend + Shader Parity**
   - Keep `lithos/shaders/` (Vulkan GLSL 450) and `lithos/src/gpu/GlShaders.hpp` (OpenGL GLSL 430 core) in sync for every gameplay/physics/visual change.
   - Mirror algorithmic changes in `lithos/src/cpu/CpuBackend.cpp` and (when applicable) `lithos/src/core/GeodesicSim.cpp`.
   - Shader pairs (20 total):
     - Compute: `genesis.comp`/`kGenesisComp`, `brush.comp`/`kBrushComp`, `tectonics.comp`/`kTectonicsComp`, `plate_heal.comp`/`kPlateHealComp`, `isostasy_volcanism.comp`/`kIsostasyComp`, `province_rift.comp`/`kProvinceRiftComp`, `weather_climate.comp`/`kWeatherComp`, `erosion_hydro.comp`/`kErosionComp`, `bio_hazard.comp`/`kBioHazardComp`, `hydro_river.comp`/`kHydroComp`, `ocean_currents.comp`/`kOceanComp`, `vitals_reduce.comp`/`kVitalsReduceComp`, `biome_relief.comp`/`kBiomeComp`, `slice_sample.comp`/`kSliceSampleComp`.
     - Graphics: `world.vert`/`kWorldVert`, `world.frag`/`kWorldFrag`, `slice.vert`/`kSliceVert`, `slice.frag`/`kSliceFrag`, `hud.vert`/`kHudVert`, `hud.frag`/`kHudFrag`.

5. **Product Constraints**
   - New **procedural** worlds (`!useBlueprint`, not Earth Era presets) always start as **Hadean Magma Earth** (molten crust, glowing lava veins, steam aloft, zero ice/rain), cooling rapidly into crust and deluge rain (`100°C → 35°C`). Custom Blueprints and Earth Era presets skip molten genesis.
   - Mid-ocean volcanic islands come from 8 deterministic slowly-drifting oceanic mantle plumes that build permanent buoyant volcanic crust (`<= 34 km`) with mild basalt erosion resistance.
   - Cross-Section drawer starts **off by default** (`slice_open` persisted in `lithos.cfg`), has an `X` dismiss button, and toggles with `Tab`.
   - No new brush tools on the left rail unless explicitly requested.
   - Never use `snowPhase` in `imageStore(outHydro, ...)` seed `.w` channel (store `0.0`).
   - Do **not** remove `#include <algorithm>` from `GeodesicMesh.cpp` (needed for `std::clamp`).

6. **Anti-Striping 3D Tectonics & Speed-Invariant Timestep**
   - **Fixed geological substep**: `main.cpp` drives `stepGeoPass` with a fixed `kFixedGeoDt = 0.20` accumulator (up to 4 substeps/frame) so `1X` and `4X` speeds execute identical physics (`0.0000%` divergence).
   - **3D Euler-pole motion + `phys.w` pulse**: All 3 backends (`tectonics.comp`, `kTectonicsComp`, `CpuBackend.cpp`) compute rigid 3D angular velocity `plateOmega = cross(pSeed, vSeed)` and accumulate per-plate angular travel in `platePhase_` (CPU side), pulsing `GpuPlate::avgStress` (`phys.w`) to `1.0` for a single `1.02 * PI / H` great-circle backward step. Never reintroduce equirectangular `invCosLat`, `poleFade` shear cliffs, per-axis CFL clamps, or `floor()` sub-pixel deadzones.
   - **Divergence sign & breakaway**: `sepVel = dot(vSrc - vSelf, bDir)` is **positive** when diverging (`> 0.0015` = rift gap) and negative when converging. Breakaway splits fire at `splitAccumMa_ >= 36.0f` along a 3D great-circle + `organicSplitNoise` fracture with a `justSplit` guard so `srcPid != pid` never overwrites newly split pixels on the same tick.
   - **Sliver healing & smooth shading**: Use stride-1 (`±1`) neighbor stencils in tectonics, `sandwiched` checks in `plate_heal` (`sameCount <= 3 || sandwiched`), `!sandwiched` guards on `bEdge` fault lines, `cosLat²`-weighted spherical averaging in `isostasy_volcanism`, and seamless periodic bilinear value noise (`96×48`, modulo-wrapped — never `& 95`) for `seedVar` instead of `floor(uv * 256.0)` tiles or diagonal sine `crevasse` stripes.

---

## 3. Build & Verification Commands

### Full Native Build (Linux with SDL3 + `glslc` + Ninja)
```bash
make -j16
# Or explicitly with headless tests enabled:
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DLITHOS_BUILD_TESTS=ON
cmake --build build/release -j$(nproc)
ctest --test-dir build/release --output-on-failure
```

### Standalone Headless Geodesic Verify (needs only `g++`, no SDL3/Vulkan!)
```bash
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Werror \
  -Ilithos/src \
  lithos/src/core/GeodesicMesh.cpp \
  lithos/src/core/GeodesicSim.cpp \
  lithos/tests/geodesic_verify.cpp \
  -o /tmp/geodesic_verify && /tmp/geodesic_verify
```
Verifies:
1. Goldberg `f=32` topology (`10242` cells, exactly `12` pentagons, unit area sum).
2. **520-step (~47 Ma) Hadean-to-modern run** at `f=40` (`16002` cells): molten start, fast cooling, steam-condensation deluge rain, emergent mid-ocean volcanic hotspot islands, automatic plate breakaway, zero `NaN`/`Inf`, continental preservation, and N/S polar roughness symmetry.
3. Head-on continent-continent mountain collision (`> 3.5 km` peaks).
4. Continental rifting opening young oceanic basalt without erasing flanking continents.
5. Priority-Flood lakes both **above and below** sea level, glacio-eustatic sea level drop/rise, and positive post-glacial rebound rate.

### Fast Pre-Commit Static Checks (Run After ANY Shader or `Types.hpp` Edit)
1. **Shader binding & parity audit** (Python):
   - Parse all 20 `R"GLSL(...)GLSL"` blocks in `lithos/src/gpu/GlShaders.hpp` and all 20 files in `lithos/shaders/`.
   - Confirm zero undeclared `imageLoad`/`imageStore`/`imageSize` (must be declared `image2D`) or `texelFetch`/`texture`/`textureLod`/`textureSize` (must be declared `sampler2D`).
   - Confirm every GL compute block has `<= 8` `image2D` bindings.
   - Confirm balanced braces and matching feature tokens (`0xB17E0001u`, `plumeBoost`, `molten`, `deluge`, `110.0`).
   - Confirm `imageStore(outHydro, ...)` does not write `snowPhase`.
2. **Uniform struct member audit** (Python):
   - Parse field names from `struct alignas(16) SimUniforms` and `WorldRenderUniforms` in `lithos/src/core/Types.hpp`.
   - Scan `lithos/src/**/*.{cpp,hpp}` (excluding `GlShaders.hpp`) for `stepU.<f>`, `simU.<f>`, `uniforms.<f>`, `simUniforms_.<f>`, `renderUniforms_.<f>`, `worldU.<f>`, `wu.<f>` and assert every `<f>` exists in the struct.
   - This catches struct/field rename bugs immediately even when SDL3/Vulkan headers are unavailable.

### Web Reference Overview
```bash
npm run build
npx tsc --noEmit
```

---

## 4. Environment Notes

- In headless/container environments without SDL3, `vulkan.h`, `glslc`, or `cmake`, you **can** still run:
  - `geodesic_verify` directly with `g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Werror`.
  - The Python shader binding/parity audit and `Types.hpp` member-name audit above.
  - `g++ -fsyntax-only` on `core/`/`cpu/`/`ui/` files with minimal temporary SDL3 stubs in `/tmp` (always clean up `/tmp` afterward).
- Note that `Simulation.cpp` and `GlBackend.cpp` are always compiled by the user's real GCC 16 + SDL3 + Ninja toolchain (`make -j16`) — **always run the `Types.hpp` member-name audit after editing either file**, especially because they are hard to full-compile without real SDL3/Vulkan headers.
- Do not modify `lithos/src/gpu/GlBackend.cpp` or `Simulation.cpp` `SimUniforms` field accesses without cross-checking `lithos/src/core/Types.hpp` lines 376–417.
