<div align="center">

  <h1>SoftwareGPU</h1>

  <p>
    <strong>A from-scratch CPU-based 3D software rendering engine in C++17 — with live DOOM integration.</strong>
  </p>

  <p>
    <img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=for-the-badge&logo=cplusplus&logoColor=white" alt="C++17" />
    <img src="https://img.shields.io/badge/C-11-A8B9CC?style=for-the-badge&logo=c&logoColor=black" alt="C11" />
    <img src="https://img.shields.io/badge/CMake-3.20%2B-064F8C?style=for-the-badge&logo=cmake&logoColor=white" alt="CMake 3.20+" />
    <img src="https://img.shields.io/badge/SDL2-Presentation%20%26%20Input-17365D?style=for-the-badge" alt="SDL2" />
    <img src="https://img.shields.io/badge/Renderer-CPU%20Software%20Rasterizer-D97706?style=for-the-badge" alt="CPU Software Rasterizer" />
    <img src="https://img.shields.io/badge/Platform-Windows%20(MSYS2%20UCRT64)-0078D6?style=for-the-badge&logo=windows&logoColor=white" alt="Windows MSYS2 UCRT64" />
    <img src="https://img.shields.io/badge/Engine-doomgeneric%20(GPL--2.0)-B91C1C?style=for-the-badge" alt="doomgeneric GPL-2.0" />
  </p>

  <p>
    <sub>
      All geometry transforms, clipping, rasterization, depth testing, texture sampling, and shading run strictly on the CPU.<br />
      SDL2 is used solely for window creation, input events, timing, and presenting the completed framebuffer.
    </sub>
  </p>

  <p>
    <a href="#features">Features</a> &nbsp;&bull;&nbsp;
    <a href="#architecture">Architecture</a> &nbsp;&bull;&nbsp;
    <a href="#prerequisites--building">Building</a> &nbsp;&bull;&nbsp;
    <a href="#running">Running</a> &nbsp;&bull;&nbsp;
    <a href="#controls">Controls</a> &nbsp;&bull;&nbsp;
    <a href="#running-tests">Tests</a> &nbsp;&bull;&nbsp;
    <a href="#doom-setup-optional">DOOM Setup</a>
  </p>

</div>

<p align="center">
  <img src="docs/header.png" alt="SoftwareGPU Header" width="100%" />
</p>

---

SoftwareGPU implements a complete 3D software rendering pipeline in C++17 without OpenGL, Direct3D, Vulkan, or hardware rasterization. It ships with both a standalone rotating 3D cube demo and a live **DOOM** integration powered by `doomgeneric`, where DOOM's original 3D view renderer (`R_RenderPlayerView`) is redirected to SoftwareGPU's custom CPU triangle rasterizer.

## Features

### Core CPU Rendering Pipeline (`SoftwareGPUCore`)
- **Math (`Math.h` / `Math.cpp`)**: Column-major `Mat4` (`identity`, `translate`, `scale`, Euler rotations, right-handed `lookAt`, and perspective projection) plus vector and colour-packing helpers.
- **Programmable CPU Shaders (`Shader.h` / `Shader.cpp`)**: Function-based vertex and fragment shader stages. The default fragment shader supports palette-indexed textures, RGBA textures, and vertex colours, along with alpha-cutout testing, vertex colour tinting, sector lighting with optional distance dimming, inverted grayscale (e.g., DOOM invulnerability), and depth-buffer visualization.
- **Clipping & Projection (`GPU.h` / `GPU.cpp`)**: Homogeneous clip-space outcode culling (trivial accept/reject) followed by Sutherland–Hodgman polygon clipping against all 6 frustum planes plus a `w >= 1e-4` near guard plane, perspective division, viewport mapping, and triangle fanning.
- **Rasterizer (`Rasterizer.h` / `Rasterizer.cpp`)**: Incremental edge-function triangle rasterization sampled at pixel centers, degenerate-triangle rejection, front/back-face culling, viewport clipping, early-Z depth testing, perspective-correct (`1/w`) attribute interpolation, and Bresenham wireframe line drawing.
- **Framebuffer (`Framebuffer.h` / `Framebuffer.cpp`)**: Row-major CPU `ARGB8888` colour buffer and `float` depth buffer with bounds-checked access, full clears, and clamped rectangular clears.
- **Textures & WAD Loader (`Texture.h` / `Texture.cpp`, `WadLoader.h` / `WadLoader.cpp`)**: Nearest-neighbor `WadFlat`, `IndexedTexture` (with optional per-texel transparency mask, power-of-two bitmask wrapping, and non-power-of-two modulo fallback), and `RgbaTexture`, plus a binary `IWAD`/`PWAD` parser and `PLAYPAL` loader.

### Live DOOM Integration (`DoomBridge` + `doom_hooks.c`)
- Uses `third_party/doomgeneric` (a portable Chocolate Doom derivative) for DOOM's game logic, physics, input, timing, and WAD runtime (no `SDL2_mixer` required).
- Intercepts `R_RenderPlayerView` to render the sky, opaque walls, floors, ceilings, masked midtextures, and billboarded sprites at **640×400** (2× DOOM's original 320×200), presented in a resizable **1280×800** window with crisp nearest-neighbor scaling.
- Triangulates DOOM sectors (including concave rooms and interior pillar holes) once per map load using edge chaining, hole bridging, and ear clipping.
- Caches decoded wall textures, flats, and sprite patches as `IndexedTexture` assets.
- Composites DOOM's 2D overlays (weapon sprites, status bar, HUD, menus, screen wipes) over the 3D framebuffer using a sentinel index, and displays non-3D screens (title screen, intermission, automap, wipes) through `GPU::drawTexturedQuad2D`.
- Supports live runtime toggles for wireframe mode, depth-buffer visualization, and switching between SoftwareGPU and the vanilla DOOM renderer.

### Platform Layer (`Window.h` / `Window.cpp`)
- Wraps SDL2 for window management, keyboard/`SDL_QUIT` polling, millisecond timing, and uploading the CPU `ARGB8888` buffer to a streaming `SDL_Texture` (hardware-accelerated renderer with automatic software renderer fallback).

## Architecture

```text
  DOOM (doomgeneric)  /  Standalone 3D Demo
          │
          ▼
    DoomBridge & doom_hooks.c   (DOOM scene extraction, sector triangulation, 2D/3D compositing)
          │
          ▼
       sgpu::GPU                (Vertex shader, outcode cull, 6-plane + w clipping, perspective divide)
          │
          ▼
     sgpu::Rasterizer           (Edge functions, early-Z test, 1/w interpolation, fragment shader)
          │
          ▼
       Framebuffer              (CPU ARGB8888 colour buffer + float depth buffer)
          │
          ▼
    Window (SDL2)               (Streaming texture upload & presentation, input events)
```

## Project Structure

```text
.
├── CMakeLists.txt
├── README.md
├── docs/
│   └── header.png              # README banner image
├── include/
│   ├── DoomBridge.h            # C/C++ bridge ABI between doomgeneric and SoftwareGPU
│   ├── Framebuffer.h           # CPU colour and depth buffer interface
│   ├── GPU.h                   # High-level pipeline coordinator
│   ├── Math.h                  # Vec2/3/4, Mat4, and math utilities
│   ├── Rasterizer.h            # Triangle and line rasterizer
│   ├── Shader.h                # Vertex/fragment shader interfaces and defaults
│   ├── Texture.h               # WadFlat, IndexedTexture, and RgbaTexture
│   ├── Vertex.h                # Vertex, ClipVertex, ScreenVertex, Fragment structs
│   ├── WadLoader.h             # IWAD/PWAD binary reader
│   └── Window.h                # SDL2 window and presentation wrapper
├── src/
│   ├── main.cpp                # Entry point, CLI parsing, IWAD discovery, standalone demo
│   ├── doom/
│   │   ├── DoomBridge.cpp      # Sector triangulation, texture cache, DOOM 3D submission & compositing
│   │   └── doom_hooks.c        # C11 hooks extracting live DOOM geometry and assets
│   ├── gpu/
│   │   ├── GPU.cpp
│   │   └── WadLoader.cpp
│   ├── math/
│   │   └── Math.cpp
│   ├── platform/
│   │   └── Window.cpp
│   └── renderer/
│       ├── Framebuffer.cpp
│       ├── Rasterizer.cpp
│       ├── Shader.cpp
│       └── Texture.cpp
├── tests/
│   ├── test_framebuffer.cpp    # Framebuffer and WadLoader unit tests
│   ├── test_rasterizer.cpp     # Coverage, culling, bounds, and near-plane clipping tests
│   └── test_depth_buffer.cpp   # Depth ordering and alpha-test discard depth tests
├── third_party/
│   └── doomgeneric/            # Bundled doomgeneric C sources (GPL-2.0)
└── game/
    └── doom/                   # Local, gitignored directory for user-supplied DOOM.WAD
```

## Prerequisites & Building

The project targets **Windows** with **C++17** (and C11 for `doomgeneric_lib`):
- **CMake** 3.20 or newer
- **GCC** (e.g., MSYS2 UCRT64) with MinGW Makefiles
- **SDL2** development headers and library (configured in `CMakeLists.txt` to look in `C:/msys64/ucrt64` by default)

> **Note on SDL2 linking:** `CMakeLists.txt` locates `SDL2` headers and `libSDL2` directly without linking `SDL2main`. The executable defines `SDL_MAIN_HANDLED` and calls `SDL_SetMainReady()` before `SDL_Init()` to avoid `SDL_main` entry-point linker errors.

Build from the project root in PowerShell:

```powershell
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build
```

## Running

### DOOM Mode (Default)
If `DOOM.WAD` (or `DOOM1.WAD`) is placed in `game/doom/` (or the current/executable directory), SoftwareGPU detects it automatically and boots DOOM:

```powershell
.\build\SoftwareGPU.exe
```

You can also pass standard DOOM command-line flags (such as `-iwad`, `-warp`, and `-skill`), which are forwarded to `doomgeneric`:

```powershell
.\build\SoftwareGPU.exe -iwad path\to\DOOM.WAD -warp 1 1 -skill 3
```

### Standalone 3D Demo
Run the rotating 3D cube demo directly (800×600; uses the `FLOOR4_8` flat from `DOOM.WAD` if found, otherwise per-face vertex colours):

```powershell
.\build\SoftwareGPU.exe --demo
```

If no IWAD is found and `-iwad` is not supplied, SoftwareGPU automatically falls back to `--demo`.

### Host CLI Options

| Option | Description |
| :--- | :--- |
| `--demo` | Launch the standalone rotating 3D cube demo instead of DOOM. |
| `--capture <ppm> [frame]` | Save a binary PPM debug screenshot at the given frame number (default: `5`) in DOOM mode. |
| `--max-frames <n>` | Exit automatically after `<n>` DOOM ticks (useful for scripted tests/captures). |
| `-iwad <path>` | Explicitly specify the DOOM IWAD path (forwarded along with other DOOM flags). |

## Controls

### DOOM Mode

| Key | Action |
| :--- | :--- |
| `Arrow Keys` / `WASD` | Move / Turn / Strafe |
| `Ctrl` / `F` | Fire |
| `Space` / `E` | Use / Open doors |
| `Shift` | Run |
| `Enter` / `Esc` | Menu |
| `Tab` | Automap |
| `` ` `` (Backquote) | Toggle wireframe mode |
| `V` | Toggle depth-buffer visualization |
| `B` | Toggle SoftwareGPU / vanilla DOOM renderer |

### Standalone Demo

| Key | Action |
| :--- | :--- |
| `` ` `` (Backquote) | Toggle wireframe mode |
| `T` | Toggle WAD texture / vertex colours (when an IWAD is available) |
| `Esc` | Quit |

## Running Tests

Deterministic unit tests are built alongside the main executable and registered with CTest:

```powershell
ctest --test-dir build --output-on-failure
```

- `test_framebuffer` — Framebuffer allocation, clears, bounds checks, palette writes, depth buffer helpers, and synthetic IWAD parsing.
- `test_rasterizer` — Triangle coverage, degenerate triangles, viewport clipping, backface culling, and near-plane frustum clipping.
- `test_depth_buffer` — Visibility ordering across draw orders and ensuring alpha-tested discarded fragments do not overwrite depth.

## DOOM Setup (Optional)

To run DOOM, create a `game/doom/` directory in the project root and place your legally obtained DOOM IWAD file (`DOOM.WAD` or `DOOM1.WAD`) there. You may optionally keep a local Chocolate Doom installation alongside it for comparison. Keep these files local and **do not commit or redistribute them** with this repository (`game/doom/` is listed in `.gitignore`).

```text
root/
└── game/
    └── doom/
        ├── DOOM.WAD
        ├── DOOM.EXE                 # optional
        └── chocolate-doom files     # optional
```

## Credits and Licensing

- **DOOM** — Created by id Software. DOOM game data and related assets remain subject to their respective copyrights and licenses.
- **Chocolate Doom** — An open-source DOOM source port by Simon Howard and contributors, licensed under the GNU GPL-2.0. [Official repository](https://github.com/chocolate-doom/chocolate-doom).
- **doomgeneric** — A portable Chocolate Doom derivative by Ozkl, licensed under the GNU GPL-2.0 (`third_party/doomgeneric/`, see `third_party/doomgeneric/LICENSE`). Used for DOOM's game logic and WAD runtime; its 3D view renderer (`R_RenderPlayerView`) is redirected to `SoftwareGPU`'s CPU triangle rasterizer. [Official repository](https://github.com/ozkl/doomgeneric).
- **SDL2** — Simple DirectMedia Layer, used for windowing, input, timing, and framebuffer presentation. [Official website and license](https://www.libsdl.org/license.php).

Chocolate Doom and the DOOM game data are separate from this project and are not included or redistributed. This project is an independent software-rendering experiment and is not affiliated with or endorsed by id Software.
