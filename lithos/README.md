# Lithos — Planetary Tectonics & Climate Sandbox

A native Linux **C++20** sandbox featuring a **3-tier engine with automatic fallback (`Vulkan` → `OpenGL 4.3 Compute` → multithreaded `CPU`)** built on **SDL3** with zero browser, React, GL-loader, or external UI-framework dependencies.

Tuned out of the box for GPUs like the **NVIDIA RTX 3070 Ti** at a **2048 × 1024** wraparound simulation grid (~2.1M cells, 8 compute passes, smooth temporal frame interpolation, live crust cross-section viewer, and a custom embedded-font observatory HUD). If Vulkan WSI fails, it falls back seamlessly to OpenGL 4.3 Core compute shaders (loaded via `SDL_GL_GetProcAddress`), and if that fails, to a multithreaded CPU backend defaulting to **512 × 256** (without overwriting your saved GPU resolution).

---

## Features

- **Coupled Tectonics & Crust Simulation (GPU Compute)**
  - Procedural plate genesis with domain-warped plates, continental cratons, oceanic crust, mid-ocean spreading ridges, subduction trenches, and mantle plumes.
  - Semi-Lagrangian rigid-plate advection, convergent mountain thickening (orogeny), divergent rifting, transform fault stress accumulation, earthquake pulse releases, isostatic buoyancy equilibrium, and volcanic magma flux.
- **Weather, Climate, Hydrology & Deep Time**
  - Prevailing Hadley / Ferrel / Polar wind belts, surface pressure gradients, Coriolis deflection, seasonal ITCZ migration (driven by axial tilt), solar luminosity, CO₂ greenhouse forcing, altitude lapse rate, ocean evaporation, orographic rainfall, rain shadows, dynamic low/high cloud decks with shadows, rivers/runoff accumulation, hydraulic/thermal/glacial erosion, sediment deposition, and ice caps.
  - Dual-timescale stepping (**Weather → Climate → Glacial → Tectonic**) with `prev`/`curr` GPU ping-pong **temporal interpolation** for smooth motion at high refresh rates.
- **Dual World Perspective**
  - Seamless east–west wraparound top-down shaded topographic relief map with bathymetry, biomes, volcanic glow, cloud shadows, wind arrow glyphs, fault boundaries, graticule grid, and **8 smoothly cross-faded diagnostic lenses**.
  - Live draggable **Crust Cross-Section Slice** drawer showing sky, clouds, rain streaks, ocean water column, glaciers, sediment strata, continental granite crust, dark basaltic oceanic crust, mountain roots, subducting oceanic slabs, fault veins, and rising magma conduits down to `-120 km`.
- **Interactive God-Mode Brushes**
  - Raise crust, carve ocean trench, seed stable craton, inject mantle hotspot/volcano, spawn moisture/storm, heat/cool anomaly, paint glaciers, and nudge wind/plate stress — hold `Shift` to invert most brushes.
- **Custom SDL3 GPU HUD & Local Snapshots**
  - Embedded procedural bitmap font atlas and vector-quad immediate-mode UI rendered directly on the Vulkan swapchain pass.
  - Non-blocking fenced GPU-to-CPU cursor telemetry readout (`LON/LAT`, elevation, crust thickness `C/O/S`, plate ID, temp, rain, ice, biome).
  - Binary world snapshot Save/Load (`F5` / `F9`).

---

## Linux Dependencies & Build Instructions

### 1. Install Prerequisites

**Arch / Manjaro:**
```bash
sudo pacman -S cmake ninja gcc sdl3 shaderc vulkan-icd-loader vulkan-tools
# Optional for --validation:
sudo pacman -S vulkan-validation-layers
```

**Fedora 41+:**
```bash
sudo dnf install cmake ninja-build gcc-c++ SDL3-devel glslc vulkan-loader-devel vulkan-tools
# Optional for --validation:
sudo dnf install vulkan-validation-layers
```

**Ubuntu / Debian:**
```bash
sudo apt install cmake ninja-build g++ glslc libvulkan-dev vulkan-tools git
# If SDL3 isn't packaged in your Ubuntu/Debian release, CMake can fetch it automatically with -DLITHOS_FETCH_SDL3=ON.
# If fetching SDL3 from source, install Wayland/X11 dev headers:
sudo apt install libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libwayland-dev libxkbcommon-dev libdecor-0-dev
# Optional for --validation:
sudo apt install vulkan-validationlayers
```

### 2. Configure & Compile (Release)

```bash
cd lithos
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

If your distro doesn't have system `SDL3` yet:
```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLITHOS_FETCH_SDL3=ON
cmake --build build -j$(nproc)
```

For a Debug build with AddressSanitizer/UBSan:
```bash
cmake -B build-dbg -G Ninja -DCMAKE_BUILD_TYPE=Debug -DLITHOS_ENABLE_ASAN=ON
cmake --build build-dbg -j$(nproc)
```

### 3. Run

From the repository root, use `make run` or `./build/release/lithos/lithos`. From inside `lithos/`:

```bash
./build/lithos
```

### Configuration (No Command-Line Options)

All settings are configured through the built-in **Startup Launcher** and the in-game **Settings Modal** (`CONFIG` button or `F10`), and automatically persisted to `$XDG_CONFIG_HOME/lithos/lithos.cfg` (or `~/.config/lithos/lithos.cfg`):

| Setting | Options | Notes |
| :--- | :--- | :--- |
| Backend | `AUTO`, `VULKAN`, `GL 4.3`, `CPU` | `AUTO` tries Vulkan → OpenGL 4.3 → CPU; restart to switch |
| Grid Resolution | `512×256`, `1024×512`, `2048×1024`, `4096×2048` | Live reallocation; auto CPU fallback uses `512×256` without overwriting saved GPU resolution |
| World Seed | Numeric input + `RANDOM` button | Generates a fresh planet on apply |
| Snapshot File | Quick slots (`world_1..3.bin`) or custom filename | Used by `SAVE`/`LOAD` (`F5`/`F9`); compatible across all 3 backends |
| Window Mode | Windowed / Fullscreen | Live toggle |
| Present Mode | `VSync` / `Mailbox` / `Immediate` | Live swapchain switch (with driver support check) |
| Vulkan Validation | Off / On | Saved immediately; restart to apply |
| Show Launcher | On / Off | Skip or show launcher screen on next boot |

> **RTX 3070 Ti Notes:** The default `2048×1024` grid uses ~290 MB of VRAM for all ping-pong `RGBA32F`/`RGBA16F`/`RG16F` textures. You can switch up to `4096×2048` (~1.1 GB VRAM) directly inside the Configuration UI.

---

## Controls

| Input | Action |
| :--- | :--- |
| `WASD` / Arrow Keys / Right- or Mid-Drag | Pan east–west (wraparound) and north–south |
| Mouse Wheel / `+` / `-` | Zoom smoothly toward cursor |
| Left-Drag on Map | Sculpt with active brush (or drag slice `A`/`B` endpoints) |
| `Shift` + Left-Drag | Invert brush (lower crust, cool, remove rain/ice) |
| `1` – `8` | Cross-fade view lens (`Relief`, `Plates`, `Elev`, `Temp`, `Rain`, `Wind`, `Crust`, `Magma`) |
| `Space` | Pause / Resume simulation |
| `Tab` | Toggle live Crust Cross-Section drawer |
| `C` | Toggle Climate Forcing sliders drawer |
| `F10` | Open / Close Configuration Settings modal |
| `R` | Regenerate a new random planet seed |
| `F5` / `F9` | Save / Load world snapshot |
| `Esc` | Close modal or quit |

---

## Verification Checklist on Linux

1. Confirm shaders compile cleanly to `shaders/*.spv` with zero warnings from `glslc` or `glslangValidator`.
2. Toggle **Vulkan Validation Layers → ON** in the Startup Launcher, restart once, and check terminal output for zero Vulkan validation errors across all compute/graphics passes.
3. Verify wraparound panning across the prime meridian seam, dragging slice endpoints `A`/`B`, and cross-fading lenses `1`–`8`.
4. Switch grid resolution inside `F10` Settings and confirm live reallocation completes cleanly.
5. Test `F5` save followed by `R` regenerate and `F9` reload to confirm exact binary snapshot round-tripping.
