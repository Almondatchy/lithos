# Lithos — GPU-Accelerated Planetary Tectonics & Climate Sandbox

A native Linux **C++20** planetary sandbox built on the **SDL3 GPU API (Vulkan + SPIR-V compute shaders)** with zero browser, React, or external UI-toolkit dependencies.

Default configuration is tuned for GPUs like the **NVIDIA RTX 3070 Ti** (`2048 × 1024` wraparound grid, ~290 MB VRAM) with presets from `512 × 256` up to `4096 × 2048` available directly in the in-game Configuration UI.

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

- **Startup Launcher** — Appears on launch with GPU info, grid resolution preset + live VRAM estimate, editable world seed + `RANDOM` button, snapshot slot/filename selector, fullscreen toggle, present mode (`VSync` / `Mailbox` / `Immediate`), Vulkan validation toggle, and a *Show Launcher on Startup* option so repeat runs can jump straight into the world.
- **In-Game Settings Modal (`CONFIG` button or `F10`)** — Change display mode, swapchain present mode, snapshot slot/name, seed, or **resize the GPU simulation grid live** without restarting. Toggling Vulkan Validation saves immediately and flags a restart notice (since Vulkan binds validation layers at device initialization).
- **Reset Defaults** — Restores the RTX 3070 Ti baseline (`2048×1024`, Windowed, VSync, `lithos_world.bin`, validation off).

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
