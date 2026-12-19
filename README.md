# Lithos — GPU-Accelerated Planetary Tectonics & Climate Sandbox

A native Linux **C++20** planetary sandbox with a resilient **3-tier simulation & rendering engine**: **Vulkan (SDL3 GPU)**, **OpenGL 4.3 Core Compute** (zero extra deps via `SDL_GL_GetProcAddress`), and a **multithreaded CPU fallback** (`std::thread` + `SDL_Renderer`). No browser, React, or external UI-toolkit dependencies.

Default configuration is tuned for GPUs like the **NVIDIA RTX 3070 Ti** (`2048 × 1024` wraparound grid on Vulkan / OpenGL 4.3, ~290 MB VRAM) and automatically drops to `512 × 256` on CPU fallback without overwriting your saved GPU grid resolution.

---

## Linux Dependencies

**Arch / Manjaro:**
```bash
sudo pacman -S cmake ninja make gcc sdl3 shaderc vulkan-icd-loader vulkan-tools
# Optional (for Vulkan validation layers toggle in Settings):
sudo pacman -S vulkan-validation-layers
```

**Fedora 41+:**
```bash
sudo dnf install cmake ninja-build make gcc-c++ SDL3-devel glslc vulkan-loader-devel vulkan-tools
# Optional:
sudo dnf install vulkan-validation-layers
```

**Ubuntu / Debian:**
```bash
sudo apt install cmake ninja-build make g++ glslc libvulkan-dev vulkan-tools git
# Optional:
sudo apt install vulkan-validationlayers
# If your Ubuntu/Debian release does not package SDL3 yet, use `make fetch-sdl3` or
# `cmake --preset fetch-sdl3` after installing X11/Wayland dev headers:
sudo apt install libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libwayland-dev libxkbcommon-dev libdecor-0-dev
```

---

## How to Compile & Run

### Option A: Using `make` (fastest)
```bash
make              # Release build (auto-uses Ninja if installed)
make run          # Build and launch Lithos
```

Other helpful targets:
```bash
make fetch-sdl3   # Auto-download & build SDL3 from GitHub if not installed
make debug        # Debug build with symbols
make asan         # Debug build with AddressSanitizer + UBSan
make install      # Install binary & SPIR-V shaders (PREFIX=/usr/local)
make clean        # Remove build/ directory
```

### Option B: Using CMake Presets
```bash
cmake --preset release
cmake --build --preset release -j$(nproc)
./build/release/lithos/lithos
```

Available presets: `release`, `debug`, `asan`, `fetch-sdl3`.

---

## In-Game Configuration UI (No Command-Line Flags)

All configuration is handled inside the graphical interface and saved automatically to `$XDG_CONFIG_HOME/lithos/lithos.cfg` (or `~/.config/lithos/lithos.cfg`, falling back to `./lithos.cfg`):

- **3-Tier Compute Backend (`AUTO`, `VULKAN`, `GL 4.3`, `CPU`)** — `AUTO` tries Vulkan first, falls back cleanly to **OpenGL 4.3 Compute** (`2048×1024` GPU-accelerated even if Vulkan WSI fails), and finally to **Multithreaded CPU** (`512×256` without overwriting your saved GPU grid). Changing backend saves immediately and shows a *Restart to switch backend* notice.
- **Startup Launcher** — Appears on launch with active backend/GPU info, grid resolution preset + live VRAM estimate, editable world seed + `RANDOM` button, snapshot slot/filename selector, backend selector, fullscreen toggle, present mode (`VSync` / `Mailbox` / `Immediate`), Vulkan validation toggle, and a *Show Launcher on Startup* option.
- **In-Game Settings Modal (`CFG [...]` button or `F10`)** — Change display mode, present mode, snapshot slot/name, seed, or **resize the simulation grid live** without restarting. World snapshots (`F5` / `F9`) are **100% cross-backend compatible** across Vulkan, OpenGL 4.3, and CPU.
- **Reset Defaults** — Restores the default profile (`AUTO` backend, `2048×1024` GPU grid, Windowed, VSync, `lithos_world.bin`, validation off).

---

## Quick Controls

| Input | Action |
| :--- | :--- |
| `WASD` / Arrows / Right- or Mid-Drag | Pan map (east–west wraparound) |
| Mouse Wheel / `+` / `-` | Zoom toward cursor |
| Left-Drag | Paint with active brush (or drag cross-section `A`/`B` endpoints) |
| `Shift` + Left-Drag | Invert brush (lower crust, cool, clear ice/rain) |
| `1` – `8` | Cross-fade view lenses (`Relief`, `Plates`, `Elev`, `Temp`, `Rain`, `Wind`, `Crust`, `Magma`) |
| `Space` | Pause / Resume |
| `Tab` | Toggle Crust Cross-Section slice drawer |
| `C` | Toggle Climate Forcing panel |
| `F10` | Open / Close Configuration Settings modal |
| `R` | Regenerate new random planet |
| `F5` / `F9` | Quick Save / Quick Load world snapshot |
| `Esc` | Close modal or quit |

See `lithos/README.md` for architecture notes and the Linux Vulkan validation checklist.

---

## Windows & Android Lite Builds

### Windows x64 (MSVC)
```powershell
cmake --preset win-msvc-release
cmake --build --preset win-msvc-release
.\build\win-msvc\lithos\Release\lithos.exe
```

### Windows x64 (MinGW-w64 cross-compile from Linux)
```bash
make win-mingw
# or:
cmake --preset win-mingw-release && cmake --build --preset win-mingw-release -j$(nproc)
```

### Android Lite (Gradle + NDK, CPU Thread Pool, Touch UI)
```bash
cd android
gradle assembleDebug
# Defaults to 512x256, landscape fullscreen, 2-finger pinch-zoom/pan, SDL_GetPrefPath storage
```

---

## World Blueprint Editor & Sim Speed

- **Pre-Generation Blueprint Editor (`DESIGN WORLD` / `BLUEPRNT`)**: Draw wraparound plate boundaries (`BORDER`), toggle continental vs. oceanic interiors (`CONT/OCN`), drag plate drift velocity arrows (`DRIFT`), and place up to 32 mantle plumes (`HOTSPOT`) before generating the planet.
- **Simulation Speed (`0.25X`, `0.5X`, `1X`, `2X`, `4X`)**: Live multiplier button in the top bar and inside `F10` Configuration, saved as `sim_speed=` in `lithos.cfg`.

