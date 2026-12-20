import { useState } from 'react';
import {
  Check,
  Copy,
  Cpu,
  Flame,
  Gauge,
  Globe2,
  Layers,
  Monitor,
  Smartphone,
  Terminal,
  Zap,
} from 'lucide-react';

type PlatformKey = 'linux' | 'win-msvc' | 'win-mingw' | 'android';

interface BuildGuide {
  id: PlatformKey;
  label: string;
  subtitle: string;
  output: string;
  defaultGrid: string;
  backends: string;
  steps: { title: string; code: string }[];
  notes: string;
}

const BUILD_GUIDES: BuildGuide[] = [
  {
    id: 'linux',
    label: 'Linux',
    subtitle: 'Arch · Fedora · Ubuntu',
    output: './build/release/lithos/lithos',
    defaultGrid: '2048 × 1024',
    backends: 'Vulkan → GL 4.3 → CPU',
    steps: [
      {
        title: 'Install dependencies (Arch / Manjaro)',
        code: 'sudo pacman -S cmake ninja make gcc sdl3 shaderc vulkan-icd-loader vulkan-tools',
      },
      {
        title: 'Install dependencies (Fedora 41+ / Ubuntu)',
        code: `# Fedora 41+
sudo dnf install cmake ninja-build make gcc-c++ SDL3-devel glslc vulkan-loader-devel

# Ubuntu / Debian (pair with make fetch-sdl3 if SDL3 is unpackaged)
sudo apt install cmake ninja-build make g++ glslc libvulkan-dev git`,
      },
      {
        title: 'Configure, compile & run',
        code: `cmake --preset release
cmake --build --preset release -j$(nproc)
./build/release/lithos/lithos`,
      },
    ],
    notes:
      'If Vulkan presentation fails under Wayland or hybrid GPUs, AUTO mode automatically drops to OpenGL 4.3 Core Compute (zero extra loader deps) and finally to the multithreaded CPU engine.',
  },
  {
    id: 'win-msvc',
    label: 'Windows (MSVC)',
    subtitle: 'Visual Studio 2022 · x64',
    output: 'build/win-msvc/lithos/Release/lithos.exe',
    defaultGrid: '2048 × 1024',
    backends: 'Vulkan → GL 4.3 → CPU',
    steps: [
      {
        title: 'Prerequisites',
        code: `# Install Visual Studio 2022 ("Desktop development with C++")
# Install Vulkan SDK (provides glslc.exe on PATH)
# SDL3 is fetched automatically via FetchContent`,
      },
      {
        title: 'Configure & build Release x64',
        code: `cmake --preset win-msvc-release
cmake --build --preset win-msvc-release`,
      },
      {
        title: 'Run',
        code: '.\\build\\win-msvc\\lithos\\Release\\lithos.exe',
      },
    ],
    notes:
      'CMake automatically copies compiled SPIR-V shaders and SDL3.dll (when shared) beside lithos.exe after linking. Config persists to %APPDATA%\\Lithos\\lithos.cfg.',
  },
  {
    id: 'win-mingw',
    label: 'Windows (MinGW-w64)',
    subtitle: 'Linux Cross-Compile · x64',
    output: 'build/win-mingw/lithos/lithos.exe',
    defaultGrid: '2048 × 1024',
    backends: 'Vulkan → GL 4.3 → CPU',
    steps: [
      {
        title: 'Install cross-compiler & shader tools on Linux',
        code: `# Arch
sudo pacman -S mingw-w64-gcc cmake ninja shaderc

# Ubuntu / Debian
sudo apt install g++-mingw-w64-x86-64 cmake ninja-build glslc`,
      },
      {
        title: 'Cross-compile via Make or CMake preset',
        code: `make win-mingw
# or:
cmake --preset win-mingw-release
cmake --build --preset win-mingw-release -j$(nproc)`,
      },
    ],
    notes:
      'Links libgcc and libstdc++ statically by default (LITHOS_MINGW_STATIC_RUNTIME=ON) and uses SDL_main.h for seamless Windows startup.',
  },
  {
    id: 'android',
    label: 'Android Lite',
    subtitle: 'Gradle + NDK · Touch CPU',
    output: 'android/app/build/outputs/apk/debug/app-debug.apk',
    defaultGrid: '512 × 256',
    backends: 'CPU Thread Pool',
    steps: [
      {
        title: 'Build from Android Studio or CLI',
        code: `cd android
gradle assembleDebug
# Targets arm64-v8a & x86_64 (minSdk 26, targetSdk 34)`,
      },
      {
        title: 'Standalone NDK CMake preset (optional)',
        code: `cmake --preset android-lite
cmake --build --preset android-lite -j$(nproc)`,
      },
    ],
    notes:
      'Compiles libmain.so with -DLITHOS_ANDROID_LITE=ON -DLITHOS_ENABLE_VULKAN=OFF, landscape fullscreen lock, enlarged touch buttons, 2-finger pinch-zoom & pan, and internal app storage via SDL_GetPrefPath.',
  },
];

const OPTIMIZATIONS = [
  {
    stage: 'Geodesic Mesh · Topology & LUTs',
    bottleneck: 'Equirectangular polar warping, chaotic South Pole convergence, and stripy geology.',
    fix: 'Goldberg hex-pentagon dual sphere (12 pentagons + hexagons) with baked neighbor, tangent, area & UV-lookup LUTs.',
    impact: 'Uniform polar cells with zero pole collapse',
  },
  {
    stage: 'Hydrology · Priority-Flood Lakes',
    bottleneck: 'Flat-bottomed basin traps and naive local-minimum lake flooding.',
    fix: 'Open-ocean BFS mask with exact Barnes Priority-Flood spillways and reusable scratch buffers for persistent lakes.',
    impact: 'Accurate above/below-sea lakes in <0.3 ms',
  },
  {
    stage: 'Atmosphere · Focused Climate Pass',
    bottleneck: 'Redundant grey ocean mist, storm-noise pressure clutter, and wind-arrow overhead.',
    fix: 'Trimmed mist & storm clutter to keep temperature, precipitation, ice sheets, rivers, and lakes at higher continental resolution.',
    impact: 'Clearer oceans and faster stepping',
  },
  {
    stage: 'OpenGL 4.3 · Compute & Telemetry',
    bottleneck: 'Undeclared inCrust binding in hydrology shader broke GL compute; blocking readbacks stalled frames.',
    fix: 'Switched hydrology crust reads to texelFetch(texCrust), audited all 20 GL/Vulkan shaders for <= 8 image slots & parity, and kept 2-slot GLsync telemetry.',
    impact: 'Full GL 4.3 parity & zero pipeline stalls',
  },
  {
    stage: 'OpenGL 4.3 & Vulkan · world.frag',
    bottleneck: 'Manual 4-tap texelFetch bilinear filtering on every continuous field plus evaluating all 10 lenses every fragment.',
    fix: 'Hardware 1-tap LINEAR filtering on continuous textures (nearest kept for plate IDs) and active-lens branch guards.',
    impact: 'Up to 4× fewer texture taps per screen pixel',
  },
];

const CONTROLS = [
  { input: 'RIFT / RIFT LAB', action: 'Toggle focused continent-and-sea rifting & collision verification mode' },
  { input: 'G / FLAT–GLOBE', action: 'Toggle switchable 2D Flat map and analytic 3D Globe view' },
  { input: 'I / RAW–BILIN–AA+BC', action: 'Cycle Interpolation & Anti-Aliasing (Off, Smooth Bilinear, Crisp Bicubic + fwidth AA)' },
  { input: 'V / VITALS', action: 'Toggle Planet Vitals telemetry & deep-time Temp/CO2/Ice/Flora/Magma history charts' },
  { input: 'EARTH / Era Picker', action: 'Load 5 Earth eras with real plate polygons, force vectors & volcanic belts' },
  { input: 'WASD / Arrows / Right-Drag', action: 'Pan flat map or gimbal-free orbit 3D globe over poles' },
  { input: 'Left-Drag (Globe + Inspect)', action: 'Orbit 3D planet smoothly with 1-finger or left-mouse drag' },
  { input: 'Mouse Wheel / + / - / Pinch', action: 'Zoom smoothly toward cursor or 2-finger pinch midpoint' },
  { input: 'Left-Drag / 1-Finger Drag', action: 'Paint Mountain, Sunken Crust, Volc Arc, Rift Zone, LIP, Rainforest, 26 Biomes, or Slice' },
  { input: 'Shift + Left-Drag', action: 'Invert brush sign or erase blueprint fault boundaries' },
  { input: '1 – 9, 0', action: 'Cross-fade 10 lenses: Relief, Plates, Elev, Temp, Rain, Wind, Crust, Magma, Flora, Curr' },
  { input: 'Space / Tab / X / C', action: 'Pause (Space), Crust Slice off by default (Tab / drawer X button), Climate & CO2 (C)' },
  { input: 'F1 / ? Chips', action: 'Open tabbed Field Guide modal & quick hover/tap tooltips' },
  { input: 'F10', action: 'Open / Close Configuration modal (backend, grid, interp, rivers, hazards)' },
  { input: 'R / F5 / F9', action: 'Regenerate seed / Quick Save / Quick Load v1–v4 cross-backend snapshot' },
];

const NEW_SYSTEMS = [
  {
    title: 'Geodesic Hex-Pentagon Grid',
    tag: 'Goldberg Dual · 12 Pentagons',
    accent: 'text-[#06B6D4]',
    desc: 'Dual Goldberg sphere mesh (12 pentagons + hexagons, N = 10·F² + 2) with baked neighbor, tangent, area, and lookup LUTs eliminates South Pole chaos, polar warping, and stripy geology.',
  },
  {
    title: 'Continental Genesis & Collisions',
    tag: 'Buoyancy · Zero-Loss Heal',
    accent: 'text-[#F59E0B]',
    desc: 'Buoyancy-ordered subduction ensures ocean plates dive beneath continents. Zero-loss plate healing, island-arc/plume genesis (gated away from active rifts), and thickness-checked collisions reliably raise mountain belts.',
  },
  {
    title: 'Priority-Flood Lakes & Salt Pans',
    tag: 'Above & Below Sea Level',
    accent: 'text-[#38BDF8]',
    desc: 'Open-ocean BFS masking and exact Barnes Priority-Flood spillways drive automatic inland lakes above and below sea level with river inflow, evaporation, overflows, and evaporite salt pans — no new brush required.',
  },
  {
    title: 'Sea Level & Glacial Rebound',
    tag: 'Glacio-Eustasy · Isostasy',
    accent: 'text-[#22C55E]',
    desc: 'Integrated land-ice volume automatically shifts global sea level while glacial loads depress lithosphere and slowly rebound viscoelastically — carving lowstand shelf canyons and drowning coastal estuaries.',
  },
  {
    title: 'Hadean Magma & Cooling Genesis',
    tag: 'Molten Start · Steam Deluge',
    accent: 'text-[#F59E0B]',
    desc: 'New procedural worlds start molten (160–290 °C, glowing lava veins, steam atmosphere, zero ice), cooling rapidly into solid crust, deluge rain (100°C → 35°C), oceans, and lakes.',
  },
  {
    title: 'Volcanic Islands & Auto Breakaway',
    tag: '8 Hotspots · 32-Plate Pool',
    accent: 'text-[#38BDF8]',
    desc: '2-stage warped continents pair with 8 drifting oceanic mantle plumes that raise permanent basaltic volcanic islands and chains, while major rifts auto-split plates into diverging daughters.',
  },
  {
    title: 'Rift Lab & 520-Step Verify',
    tag: 'RIFT Toggle · Zero-NaN Suite',
    accent: 'text-[#F59E0B]',
    desc: 'Minimal in-app RIFT / RIFT LAB mode isolates rifting and collisions, paired with a 520-step (~47 Ma) headless geodesic_verify suite validating cooling, deluge rain, islands, splits, lakes, and polar symmetry.',
  },
  {
    title: 'Mist-Free Focused Weather',
    tag: 'Temp · Rain · Ice · Rivers',
    accent: 'text-[#06B6D4]',
    desc: 'Removed hazy grey ocean mist, storm-noise pressure clutter, and wind-arrow noise so temperature, precipitation, ice sheets, rivers, and vivid lakes render sharply at higher continental focus.',
  },
  {
    title: 'Glaciers, Meanders & Seafloor',
    tag: 'Sunken Granite · 5 Earth Eras',
    accent: 'text-[#38BDF8]',
    desc: 'Coupled glacial U-valleys, meandering rivers, coastal deltas, sedimentary bedding, shaded ridges/fractures/seamounts, sunken continental crust, and 5 real Earth plate-polygon eras.',
  },
  {
    title: 'Collapsible Crust Slice',
    tag: 'Off by Default · X & Persisted',
    accent: 'text-slate-200',
    desc: 'The bottom side-view cross-section drawer starts hidden so the full planet stays unobstructed. Open via Tab, dismiss anytime with the header X button, and state persists in lithos.cfg (slice_open).',
  },
];

function CopyButton({ text }: { text: string }) {
  const [copied, setCopied] = useState(false);

  const handleCopy = () => {
    navigator.clipboard?.writeText(text).then(() => {
      setCopied(true);
      window.setTimeout(() => setCopied(false), 1600);
    });
  };

  return (
    <button
      type="button"
      onClick={handleCopy}
      className="inline-flex items-center gap-1.5 border border-[#1E293B] bg-[#0B1218] px-2.5 py-1 font-mono text-[11px] uppercase tracking-wider text-slate-300 transition hover:border-[#06B6D4] hover:text-[#06B6D4]"
      aria-label="Copy command"
    >
      {copied ? <Check className="h-3.5 w-3.5 text-[#06B6D4]" /> : <Copy className="h-3.5 w-3.5" />}
      {copied ? 'Copied' : 'Copy'}
    </button>
  );
}

export function App() {
  const [activePlatform, setActivePlatform] = useState<PlatformKey>('linux');
  const guide = BUILD_GUIDES.find((g) => g.id === activePlatform) ?? BUILD_GUIDES[0];

  return (
    <div className="min-h-screen bg-[#07090E] text-[#E6EDF3] obs-grid-bg">
      {/* Top Hairline Navigation Bar */}
      <header className="sticky top-0 z-20 border-b border-[#1E293B] bg-[#07090E]/92 backdrop-blur">
        <div className="mx-auto flex max-w-6xl items-center justify-between px-6 py-3.5">
          <div className="flex items-center gap-3">
            <span className="h-5 w-1.5 bg-[#F59E0B]" />
            <span className="font-mono text-sm font-semibold tracking-[0.18em] text-white">
              LITHOS
            </span>
            <span className="hidden font-mono text-[11px] tracking-wider text-slate-400 sm:inline">
              / C++20 · SDL3 · 3-TIER ENGINE
            </span>
          </div>
          <nav className="flex items-center gap-5 font-mono text-[11px] uppercase tracking-wider text-slate-400">
            <a href="#architecture" className="transition hover:text-[#06B6D4]">Architecture</a>
            <a href="#optimizations" className="transition hover:text-[#06B6D4]">Performance</a>
            <a href="#blueprint" className="hidden transition hover:text-[#06B6D4] sm:inline">Blueprint</a>
            <a href="#build" className="transition hover:text-[#F59E0B]">Build</a>
          </nav>
        </div>
      </header>

      <main className="mx-auto max-w-6xl px-6 py-12 space-y-16">
        {/* Hero Section */}
        <section className="grid gap-10 border-b border-[#1E293B] pb-12 lg:grid-cols-12 lg:items-center">
          <div className="space-y-6 lg:col-span-7">
            <p className="font-mono text-[11px] uppercase tracking-[0.22em] text-[#06B6D4]">
              Project Reference &amp; Build Manual
            </p>
            <h1 className="text-4xl font-semibold tracking-tight text-white sm:text-5xl">
              Planetary tectonics, weather &amp; deep-time sandbox.
            </h1>
            <p className="max-w-2xl text-base leading-relaxed text-slate-300">
              Lithos is a native C++20 simulation built directly on SDL3 with zero external UI or GL-loader dependencies.
              It automatically selects <strong className="text-white">Vulkan</strong>, falls back to{' '}
              <strong className="text-white">OpenGL 4.3 Compute</strong>, or runs on a persistent{' '}
              <strong className="text-white">CPU thread pool</strong> — starting every new world as a molten Hadean Magma
              Earth that cools into solid crust and deluge rain, backed by a geodesic hex-pentagon mesh, permanent mid-ocean
              volcanic islands, automatic plate breakaway, Priority-Flood lakes above and below sea level, glacio-eustatic
              rebound, an in-app <strong className="text-white">RIFT LAB</strong> with 520-step headless tests, and a default-off
              Cross-Section drawer.
            </p>

            <div className="grid grid-cols-2 gap-px border border-[#1E293B] bg-[#1E293B] sm:grid-cols-4">
              <div className="bg-[#0F1622] p-3.5">
                <div className="font-mono text-[10px] uppercase tracking-wider text-slate-400">GPU Grid</div>
                <div className="mt-1 font-mono text-sm font-medium text-white tabular-nums">2048×1024</div>
              </div>
              <div className="bg-[#0F1622] p-3.5">
                <div className="font-mono text-[10px] uppercase tracking-wider text-slate-400">CPU / Lite Grid</div>
                <div className="mt-1 font-mono text-sm font-medium text-white tabular-nums">512×256</div>
              </div>
              <div className="bg-[#0F1622] p-3.5">
                <div className="font-mono text-[10px] uppercase tracking-wider text-slate-400">Sim Speed</div>
                <div className="mt-1 font-mono text-sm font-medium text-[#F59E0B] tabular-nums">0.25× – 4×</div>
              </div>
              <div className="bg-[#0F1622] p-3.5">
                <div className="font-mono text-[10px] uppercase tracking-wider text-slate-400">Targets</div>
                <div className="mt-1 font-mono text-sm font-medium text-[#06B6D4]">LNX · WIN · AND</div>
              </div>
            </div>
          </div>

          {/* Inline SVG Tectonic Cross-Section Schematic */}
          <div className="lg:col-span-5">
            <div className="border border-[#1E293B] bg-[#0F1622]">
              <div className="flex items-center justify-between border-b border-[#1E293B] px-4 py-2 font-mono text-[10px] uppercase tracking-wider text-slate-400">
                <span>Crust Slice Schematic · -120 km</span>
                <span className="text-[#F59E0B]">Live Transect</span>
              </div>
              <svg viewBox="0 0 420 230" className="block w-full" role="img" aria-label="Subduction zone cross-section diagram">
                <defs>
                  <linearGradient id="mantleGrad" x1="0" y1="0" x2="0" y2="1">
                    <stop offset="0%" stopColor="#2A120A" />
                    <stop offset="100%" stopColor="#7C2D12" />
                  </linearGradient>
                  <linearGradient id="plumeGrad" x1="0" y1="1" x2="0" y2="0">
                    <stop offset="0%" stopColor="#F59E0B" stopOpacity="0.9" />
                    <stop offset="100%" stopColor="#EF4444" stopOpacity="0.2" />
                  </linearGradient>
                  <linearGradient id="oceanGrad" x1="0" y1="0" x2="0" y2="1">
                    <stop offset="0%" stopColor="#06B6D4" stopOpacity="0.55" />
                    <stop offset="100%" stopColor="#0E3B52" stopOpacity="0.95" />
                  </linearGradient>
                </defs>
                {/* Sky */}
                <rect x="0" y="0" width="420" height="86" fill="#07090E" />
                {/* Subtle cloud deck */}
                <ellipse cx="95" cy="34" rx="46" ry="8" fill="#94A3B8" fillOpacity="0.25" />
                <ellipse cx="290" cy="28" rx="58" ry="10" fill="#CBD5E1" fillOpacity="0.22" />
                {/* Mantle base */}
                <rect x="0" y="138" width="420" height="92" fill="url(#mantleGrad)" />
                {/* Ocean water column */}
                <path d="M0,92 L185,92 L195,126 L0,108 Z" fill="url(#oceanGrad)" />
                {/* Subducting oceanic slab */}
                <path d="M0,106 L178,106 L252,202 L226,216 L160,126 L0,124 Z" fill="#1E293B" stroke="#475569" strokeWidth="1" />
                {/* Continental crust + mountain orogeny */}
                <path d="M180,96 L218,74 L252,58 L286,70 L328,84 L420,86 L420,148 L272,158 L234,148 L195,126 Z" fill="#47413B" stroke="#64748B" strokeWidth="1" />
                {/* Sediments */}
                <path d="M180,96 L218,74 L252,58 L286,70 L328,84 L420,86 L420,94 L326,93 L284,81 L252,70 L216,86 L186,105 Z" fill="#9F865B" fillOpacity="0.72" />
                {/* Rising magma plume */}
                <path d="M352,230 Q356,178 340,142 Q330,114 344,82 L352,82 Q342,114 358,144 Q374,178 372,230 Z" fill="url(#plumeGrad)" />
                <path d="M238,176 Q244,132 252,58" stroke="#F59E0B" strokeWidth="2.5" strokeDasharray="4 4" fill="none" />
                {/* Graticule depth ticks */}
                <line x1="0" y1="92" x2="420" y2="92" stroke="#06B6D4" strokeOpacity="0.35" strokeDasharray="3 4" />
                <text x="12" y="85" fontFamily="JetBrains Mono, monospace" fontSize="9" fill="#06B6D4">0 KM SEA LEVEL</text>
                <text x="12" y="149" fontFamily="JetBrains Mono, monospace" fontSize="9" fill="#94A3B8">OCEANIC SLAB</text>
                <text x="235" y="48" fontFamily="JetBrains Mono, monospace" fontSize="9" fill="#F59E0B">OROGENY</text>
                <text x="320" y="218" fontFamily="JetBrains Mono, monospace" fontSize="9" fill="#FCD34D">HOTSPOT PLUME</text>
              </svg>
            </div>
          </div>
        </section>

        {/* 3-Tier Engine Architecture */}
        <section id="architecture" className="space-y-6">
          <div className="flex flex-col gap-1 border-l-2 border-[#06B6D4] pl-4">
            <span className="font-mono text-[10px] uppercase tracking-[0.2em] text-[#06B6D4]">
              Resilient Fallback Chain
            </span>
            <h2 className="text-2xl font-semibold text-white">3-Tier Simulation &amp; Render Engine</h2>
          </div>

          <div className="grid gap-4 md:grid-cols-3">
            <div className="border border-[#1E293B] bg-[#0F1622] p-5 space-y-3">
              <div className="flex items-center justify-between">
                <Zap className="h-5 w-5 text-[#06B6D4]" />
                <span className="font-mono text-[10px] uppercase tracking-wider text-[#06B6D4]">Tier 1 · Primary</span>
              </div>
              <h3 className="text-lg font-semibold text-white">Vulkan (SDL3 GPU)</h3>
              <p className="text-sm leading-relaxed text-slate-300">
                14 SPIR-V compute passes (including rifting/LIPs, ocean gyres, hydrology, and vitals reduction) with ping-pong
                FP32/FP16 textures, Catmull-Rom bicubic + <code className="font-mono text-xs text-slate-200">fwidth</code> AA, analytic 3D Globe raycasting, and an embedded bitmap HUD.
              </p>
              <div className="border-t border-[#1E293B] pt-2.5 font-mono text-[11px] text-slate-400">
                Default: 2048×1024 · ~384 MB VRAM
              </div>
            </div>

            <div className="border border-[#1E293B] bg-[#0F1622] p-5 space-y-3">
              <div className="flex items-center justify-between">
                <Layers className="h-5 w-5 text-[#F59E0B]" />
                <span className="font-mono text-[10px] uppercase tracking-wider text-[#F59E0B]">Tier 2 · Fallback</span>
              </div>
              <h3 className="text-lg font-semibold text-white">OpenGL 4.3 Compute</h3>
              <p className="text-sm leading-relaxed text-slate-300">
                Zero-dependency runtime loader via <code className="font-mono text-xs text-slate-200">SDL_GL_GetProcAddress</code>.
                Remapped image bindings (0..7) for strict NVIDIA/Mesa limits and a 2-slot <code className="font-mono text-xs text-slate-200">GLsync</code> fence ring.
              </p>
              <div className="border-t border-[#1E293B] pt-2.5 font-mono text-[11px] text-slate-400">
                Default: 2048×1024 · Auto-safe resize
              </div>
            </div>

            <div className="border border-[#1E293B] bg-[#0F1622] p-5 space-y-3">
              <div className="flex items-center justify-between">
                <Cpu className="h-5 w-5 text-slate-200" />
                <span className="font-mono text-[10px] uppercase tracking-wider text-slate-400">Tier 3 · Safe / Lite</span>
              </div>
              <h3 className="text-lg font-semibold text-white">CPU Thread Pool</h3>
              <p className="text-sm leading-relaxed text-slate-300">
                Persistent worker thread pool with precomputed latitude, storm-noise, and dither lookup tables.
                Also powers the lean Android Lite touch edition with identical binary snapshots.
              </p>
              <div className="border-t border-[#1E293B] pt-2.5 font-mono text-[11px] text-slate-400">
                Default: 512×256 (GPU cfg preserved)
              </div>
            </div>
          </div>

          <div className="grid gap-4 sm:grid-cols-2 lg:grid-cols-4">
            {NEW_SYSTEMS.map((sys) => (
              <div key={sys.title} className="border border-[#1E293B] bg-[#0F1622] p-4 space-y-2">
                <div className={`font-mono text-[10px] uppercase tracking-wider ${sys.accent}`}>
                  {sys.tag}
                </div>
                <h3 className="text-base font-semibold text-white">{sys.title}</h3>
                <p className="text-xs leading-relaxed text-slate-300">{sys.desc}</p>
              </div>
            ))}
          </div>
        </section>

        {/* Frame-Loop Bottlenecks & Optimizations */}
        <section id="optimizations" className="space-y-6">
          <div className="flex flex-col gap-1 border-l-2 border-[#F59E0B] pl-4">
            <span className="font-mono text-[10px] uppercase tracking-[0.2em] text-[#F59E0B]">
              Performance Engineering
            </span>
            <h2 className="text-2xl font-semibold text-white">Frame-Loop Bottlenecks &amp; Optimizations</h2>
            <p className="text-sm text-slate-400">
              An internal silent profiler (<code className="font-mono text-xs text-slate-300">LITHOS_ENABLE_PROFILER_LOG=1</code>) measures
              every stage without cluttering the HUD. The longest passes identified and resolved:
            </p>
          </div>

          <div className="overflow-x-auto border border-[#1E293B] bg-[#0F1622]">
            <table className="w-full text-left text-sm">
              <thead className="border-b border-[#1E293B] bg-[#0B1218] font-mono text-[11px] uppercase tracking-wider text-slate-400">
                <tr>
                  <th className="px-4 py-3">Stage / Backend</th>
                  <th className="px-4 py-3">Longest Bottleneck</th>
                  <th className="px-4 py-3">Optimization Applied</th>
                  <th className="px-4 py-3">Result</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-[#1E293B]">
                {OPTIMIZATIONS.map((row) => (
                  <tr key={row.stage} className="align-top">
                    <td className="whitespace-nowrap px-4 py-3.5 font-mono text-xs font-medium text-[#06B6D4]">
                      {row.stage}
                    </td>
                    <td className="px-4 py-3.5 text-slate-300">{row.bottleneck}</td>
                    <td className="px-4 py-3.5 text-slate-200">{row.fix}</td>
                    <td className="px-4 py-3.5 font-mono text-xs text-[#F59E0B]">{row.impact}</td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
        </section>

        {/* Pre-Generation Blueprint Editor & Sim Speed */}
        <section id="blueprint" className="grid gap-6 md:grid-cols-12">
          <div className="border border-[#1E293B] bg-[#0F1622] p-6 space-y-4 md:col-span-7">
            <div className="flex items-center gap-2.5 text-[#06B6D4]">
              <Globe2 className="h-5 w-5" />
              <span className="font-mono text-[11px] uppercase tracking-[0.2em]">Pre-Generation Mode</span>
            </div>
            <h2 className="text-xl font-semibold text-white">World Blueprint Editor</h2>
            <p className="text-sm leading-relaxed text-slate-300">
              Open <strong className="text-white">DESIGN WORLD</strong> from the Launcher or{' '}
              <strong className="text-white">BLUEPRNT</strong> inside the sandbox to author tectonic plates on a wraparound
              512×256 canvas before genesis runs on Vulkan, OpenGL 4.3, or CPU:
            </p>
            <div className="grid gap-3 sm:grid-cols-2">
              <div className="border border-[#1E293B] bg-[#0B1218] p-3">
                <div className="font-mono text-xs font-medium text-[#F59E0B]">BORDER</div>
                <p className="mt-1 text-xs text-slate-300">
                  Draw wraparound fault loops; flood-fill rebuilds plate IDs automatically on release. Hold Shift or toggle ERASE to remove.
                </p>
              </div>
              <div className="border border-[#1E293B] bg-[#0B1218] p-3">
                <div className="font-mono text-xs font-medium text-[#06B6D4]">CONT / OCN</div>
                <p className="mt-1 text-xs text-slate-300">
                  Click any plate interior to toggle buoyant continental craton vs. dense oceanic basalt crust.
                </p>
              </div>
              <div className="border border-[#1E293B] bg-[#0B1218] p-3">
                <div className="font-mono text-xs font-medium text-white">DRIFT</div>
                <p className="mt-1 text-xs text-slate-300">
                  Drag from a plate to orient its velocity arrow — drives convergent trenches, mountain arcs, and spreading ridges.
                </p>
              </div>
              <div className="border border-[#1E293B] bg-[#0B1218] p-3">
                <div className="flex items-center gap-1.5 font-mono text-xs font-medium text-[#F59E0B]">
                  <Flame className="h-3.5 w-3.5" /> HOTSPOT
                </div>
                <p className="mt-1 text-xs text-slate-300">
                  Place or remove up to 32 mantle plume seeds that inject heat, magma flux, and volcanic island chains at genesis.
                </p>
              </div>
            </div>
          </div>

          <div className="border border-[#1E293B] bg-[#0F1622] p-6 space-y-4 md:col-span-5 flex flex-col justify-between">
            <div className="space-y-4">
              <div className="flex items-center gap-2.5 text-[#F59E0B]">
                <Gauge className="h-5 w-5" />
                <span className="font-mono text-[11px] uppercase tracking-[0.2em]">Simulation Speed</span>
              </div>
              <h2 className="text-xl font-semibold text-white">Global Speed Multiplier</h2>
              <p className="text-sm leading-relaxed text-slate-300">
                Persisted as <code className="font-mono text-xs text-slate-200">sim_speed</code> in{' '}
                <code className="font-mono text-xs text-slate-200">lithos.cfg</code> and cycled live from the top bar or F10 Configuration modal.
                Stacks cleanly with the Time Regime (Weather / Seasons / Glacial / Tectonic) and Warp slider.
              </p>
              <div className="grid grid-cols-5 gap-px border border-[#1E293B] bg-[#1E293B]">
                {['0.25X', '0.5X', '1X', '2X', '4X'].map((preset) => (
                  <div
                    key={preset}
                    className={`py-2.5 text-center font-mono text-xs tabular-nums ${
                      preset === '1X'
                        ? 'bg-[#06B6D4]/15 text-[#06B6D4]'
                        : preset === '4X'
                          ? 'bg-[#F59E0B]/15 text-[#F59E0B]'
                          : 'bg-[#0B1218] text-slate-300'
                    }`}
                  >
                    {preset}
                  </div>
                ))}
              </div>
            </div>
            <p className="border-t border-[#1E293B] pt-3 font-mono text-[11px] text-slate-400">
              Tip: Use 0.25× to slow storm decks or inspect active faults; use 4× for rapid deep-time orogeny.
            </p>
          </div>
        </section>

        {/* Cross-Platform Build Guides */}
        <section id="build" className="space-y-6">
          <div className="flex flex-col gap-1 border-l-2 border-[#06B6D4] pl-4">
            <span className="font-mono text-[10px] uppercase tracking-[0.2em] text-[#06B6D4]">
              Multi-Platform Compilation
            </span>
            <h2 className="text-2xl font-semibold text-white">Build Instructions</h2>
          </div>

          <div className="border border-[#1E293B] bg-[#0F1622]">
            {/* Platform Selector Tabs */}
            <div className="grid grid-cols-2 border-b border-[#1E293B] bg-[#0B1218] sm:grid-cols-4">
              {BUILD_GUIDES.map((g) => {
                const active = g.id === activePlatform;
                const Icon =
                  g.id === 'android' ? Smartphone : g.id === 'linux' ? Terminal : Monitor;
                return (
                  <button
                    key={g.id}
                    type="button"
                    onClick={() => setActivePlatform(g.id)}
                    className={`flex items-center gap-2.5 border-r border-[#1E293B] px-4 py-3 text-left transition last:border-r-0 ${
                      active
                        ? 'bg-[#0F1622] text-white border-b-2 border-b-[#06B6D4]'
                        : 'text-slate-400 hover:bg-[#0F1622]/60 hover:text-slate-200'
                    }`}
                  >
                    <Icon className={`h-4 w-4 ${active ? 'text-[#06B6D4]' : 'text-slate-500'}`} />
                    <div>
                      <div className="font-mono text-xs font-medium">{g.label}</div>
                      <div className="text-[10px] text-slate-400">{g.subtitle}</div>
                    </div>
                  </button>
                );
              })}
            </div>

            {/* Active Guide Content */}
            <div className="p-6 space-y-5">
              <div className="grid gap-px border border-[#1E293B] bg-[#1E293B] sm:grid-cols-3">
                <div className="bg-[#0B1218] px-4 py-2.5">
                  <div className="font-mono text-[10px] uppercase tracking-wider text-slate-400">Output</div>
                  <div className="mt-0.5 font-mono text-xs text-white break-all">{guide.output}</div>
                </div>
                <div className="bg-[#0B1218] px-4 py-2.5">
                  <div className="font-mono text-[10px] uppercase tracking-wider text-slate-400">Default Grid</div>
                  <div className="mt-0.5 font-mono text-xs text-[#06B6D4] tabular-nums">{guide.defaultGrid}</div>
                </div>
                <div className="bg-[#0B1218] px-4 py-2.5">
                  <div className="font-mono text-[10px] uppercase tracking-wider text-slate-400">Backend Order</div>
                  <div className="mt-0.5 font-mono text-xs text-[#F59E0B]">{guide.backends}</div>
                </div>
              </div>

              <div className="space-y-4">
                {guide.steps.map((step) => (
                  <div key={step.title} className="space-y-1.5">
                    <div className="flex items-center justify-between gap-2">
                      <span className="font-mono text-[11px] uppercase tracking-wider text-slate-300">
                        {step.title}
                      </span>
                      <CopyButton text={step.code} />
                    </div>
                    <pre className="overflow-x-auto border border-[#1E293B] bg-[#07090E] p-3.5 font-mono text-xs leading-relaxed text-[#E6EDF3]">
                      <code>{step.code}</code>
                    </pre>
                  </div>
                ))}
              </div>

              <p className="border-l-2 border-[#1E293B] pl-3.5 text-sm text-slate-400">{guide.notes}</p>
            </div>
          </div>
        </section>

        {/* Controls & Config Reference */}
        <section className="grid gap-6 pb-8 lg:grid-cols-12">
          <div className="border border-[#1E293B] bg-[#0F1622] lg:col-span-8">
            <div className="border-b border-[#1E293B] bg-[#0B1218] px-5 py-3 font-mono text-[11px] uppercase tracking-wider text-slate-300">
              Controls &amp; Touch Gestures
            </div>
            <div className="divide-y divide-[#1E293B]">
              {CONTROLS.map((c) => (
                <div key={c.input} className="flex flex-col gap-1 px-5 py-2.5 sm:flex-row sm:items-center sm:justify-between">
                  <span className="font-mono text-xs text-[#06B6D4]">{c.input}</span>
                  <span className="text-sm text-slate-300">{c.action}</span>
                </div>
              ))}
            </div>
          </div>

          <div className="border border-[#1E293B] bg-[#0F1622] lg:col-span-4 flex flex-col">
            <div className="border-b border-[#1E293B] bg-[#0B1218] px-5 py-3 font-mono text-[11px] uppercase tracking-wider text-slate-300">
              Config Persistence (lithos.cfg)
            </div>
            <div className="p-5 space-y-3 text-sm text-slate-300 flex-1">
              <div>
                <div className="font-mono text-[10px] uppercase tracking-wider text-slate-400">Linux</div>
                <code className="font-mono text-xs text-white">$XDG_CONFIG_HOME/lithos/lithos.cfg</code>
              </div>
              <div>
                <div className="font-mono text-[10px] uppercase tracking-wider text-slate-400">Windows</div>
                <code className="font-mono text-xs text-white">%APPDATA%\Lithos\lithos.cfg</code>
              </div>
              <div>
                <div className="font-mono text-[10px] uppercase tracking-wider text-slate-400">Android Lite</div>
                <code className="font-mono text-xs text-white">SDL_GetPrefPath("lithos", "Lithos")</code>
              </div>
              <p className="border-t border-[#1E293B] pt-3 text-xs leading-relaxed text-slate-400">
                Zero command-line flags required. Binary world snapshots v1–v4 (<code className="font-mono text-slate-300">F5</code> /{' '}
                <code className="font-mono text-slate-300">F9</code>) include hydrology, provinces, ocean currents, and vitals history across Vulkan, OpenGL 4.3, and CPU.
              </p>
            </div>
          </div>
        </section>
      </main>

      <footer className="border-t border-[#1E293B] bg-[#07090E] py-6">
        <div className="mx-auto flex max-w-6xl flex-col items-start justify-between gap-2 px-6 font-mono text-[11px] text-slate-500 sm:flex-row sm:items-center">
          <span>LITHOS · PLANETARY TECTONICS &amp; CLIMATE SANDBOX</span>
          <span>C++20 · SDL3 · SPIR-V · GL 4.3 · CPU</span>
        </div>
      </footer>
    </div>
  );
}

export default App;
