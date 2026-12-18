/*
 * File: main.cpp
 *
 * Purpose:
 * Entry point for SoftwareGPU. Launches DOOM (via doomgeneric) rendered on
 * SoftwareGPU's custom CPU 3D triangle rasterizer when a DOOM IWAD is found,
 * or runs a standalone rotating 3D cube demo when --demo is passed or no IWAD
 * is available.
 *
 * Responsibilities:
 * - Parse host CLI options (--demo, --capture <ppm> [frame], --max-frames <n>)
 *   and forward remaining flags (e.g. -iwad, -warp 1 1, -skill 3) to DOOM.
 * - Locate DOOM.WAD automatically across common working/executable paths.
 * - Run the doomgeneric_Create / doomgeneric_Tick main loop until exit.
 * - Provide a standalone 3D software-rendering demo (rotating cube + WAD flat
 *   or gradient) exercising sgpu::GPU, Shader, Rasterizer, and Window.
 *
 * Interfaces and dependencies:
 * - Depends on DoomBridge.h, doomgeneric.h, GPU.h, Math.h, Texture.h,
 *   WadLoader.h, Window.h, and SDL_keycode.h.
 *
 * Implementation work belonging here:
 * - Startup, CLI parsing, demo scene loop, and shutdown coordination.
 *
 * Work belonging elsewhere:
 * - Core rendering lives in GPU/Rasterizer/Shader/Framebuffer.
 * - DOOM scene extraction and 2D/3D compositing live in DoomBridge.
 *
 * Invariants:
 * - SDL_MAIN_HANDLED is defined by CMake; Window::init invokes SDL_SetMainReady().
 * - Standard DOOM arguments are preserved verbatim for doomgeneric_Create.
 */

#include "DoomBridge.h"
#include "GPU.h"
#include "Math.h"
#include "Texture.h"
#include "WadLoader.h"
#include "Window.h"

#include <SDL_keycode.h>

extern "C" {
#include "doomgeneric.h"
}

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::string findDefaultIwad(const char* argv0) {
    std::vector<fs::path> candidates = {
        "game/doom/DOOM.WAD",
        "../game/doom/DOOM.WAD",
        "../../game/doom/DOOM.WAD",
        "DOOM.WAD",
        "doom.wad",
        "game/doom/DOOM1.WAD",
        "../game/doom/DOOM1.WAD",
        "DOOM1.WAD"
    };

    if (argv0 && argv0[0] != '\0') {
        std::error_code ec;
        fs::path exePath = fs::absolute(fs::path(argv0), ec);
        if (!ec) {
            fs::path exeDir = exePath.parent_path();
            candidates.push_back(exeDir / "DOOM.WAD");
            candidates.push_back(exeDir / "game/doom/DOOM.WAD");
            candidates.push_back(exeDir / "../game/doom/DOOM.WAD");
            candidates.push_back(exeDir / "DOOM1.WAD");
        }
    }

    std::error_code ec;
    for (const auto& p : candidates) {
        if (fs::is_regular_file(p, ec)) {
            return p.string();
        }
    }
    return {};
}

int runStandaloneDemo(const std::string& iwadPath) {
    constexpr int W = 800;
    constexpr int H = 600;

    Window window;
    if (!window.init("SoftwareGPU 3D Demo", W, H, W, H, true)) {
        return 1;
    }

    sgpu::GPU gpu(W, H);
    IndexedTexture flatTex;
    std::vector<uint32_t> palette;
    bool hasFlat = false;

    if (!iwadPath.empty()) {
        WadLoader loader;
        if (loader.load(iwadPath)) {
            palette = loader.loadPalette();
            std::vector<uint8_t> raw = loader.getLumpData("FLOOR4_8");
            if (raw.size() >= 4096 && palette.size() == 256) {
                raw.resize(4096);
                flatTex.setData(64, 64, std::move(raw));
                hasFlat = true;
            }
        }
    }

    bool wireframe = false;
    bool useTex = hasFlat;
    std::cout << "SoftwareGPU Standalone Demo\n"
              << "  [`] Toggle wireframe\n"
              << "  [T] Toggle texture / vertex colors\n"
              << "  [ESC] Quit\n";

    // Unit cube centered at origin, CCW faces viewed from outside.
    const sgpu::Vec3 p[8] = {
        {-1, -1,  1}, { 1, -1,  1}, { 1,  1,  1}, {-1,  1,  1}, // Front (+Z)
        {-1, -1, -1}, { 1, -1, -1}, { 1,  1, -1}, {-1,  1, -1}  // Back  (-Z)
    };
    const int faces[6][4] = {
        {0, 1, 2, 3}, // +Z
        {5, 4, 7, 6}, // -Z
        {1, 5, 6, 2}, // +X
        {4, 0, 3, 7}, // -X
        {3, 2, 6, 7}, // +Y
        {4, 5, 1, 0}  // -Y
    };
    const sgpu::Vec4 colors[6] = {
        {0.95f, 0.30f, 0.30f, 1.0f},
        {0.30f, 0.90f, 0.40f, 1.0f},
        {0.30f, 0.55f, 0.95f, 1.0f},
        {0.95f, 0.85f, 0.25f, 1.0f},
        {0.85f, 0.35f, 0.90f, 1.0f},
        {0.25f, 0.90f, 0.90f, 1.0f}
    };

    sgpu::Mat4 view = sgpu::Mat4::lookAt({0.0f, 1.4f, 4.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
    sgpu::Mat4 proj = sgpu::Mat4::perspective(60.0f * sgpu::DEG_TO_RAD, static_cast<float>(W) / H, 0.1f, 100.0f);
    uint32_t startMs = Window::getTicksMs();

    while (window.isOpen()) {
        window.pollEvents([&](int32_t sym, bool pressed) {
            if (!pressed) return;
            if (sym == SDLK_ESCAPE) window.close();
            if (sym == SDLK_BACKQUOTE) wireframe = !wireframe;
            if (sym == SDLK_t && hasFlat) useTex = !useTex;
        });

        float t = static_cast<float>(Window::getTicksMs() - startMs) * 0.001f;
        sgpu::Mat4 model = sgpu::Mat4::rotateY(t * 0.9f) * sgpu::Mat4::rotateX(t * 0.6f);

        gpu.clear(0xFF181C24u, 1.0f);

        sgpu::RasterState rs;
        rs.depthTest = true;
        rs.depthWrite = true;
        rs.cullMode = sgpu::CullMode::Back;
        rs.wireframe = wireframe;
        gpu.setRasterState(rs);

        sgpu::Uniforms u;
        u.mvp = proj * view * model;
        if (useTex && hasFlat) {
            u.indexedTex = &flatTex;
            u.palette = palette.data();
        }
        gpu.setUniforms(u);

        for (int f = 0; f < 6; ++f) {
            sgpu::Vec4 c = (useTex && hasFlat) ? sgpu::Vec4{1, 1, 1, 1} : colors[f];
            sgpu::Vertex v0{p[faces[f][0]], {0, 1}, c, 1.0f};
            sgpu::Vertex v1{p[faces[f][1]], {1, 1}, c, 1.0f};
            sgpu::Vertex v2{p[faces[f][2]], {1, 0}, c, 1.0f};
            sgpu::Vertex v3{p[faces[f][3]], {0, 0}, c, 1.0f};
            gpu.drawQuad(v0, v1, v2, v3);
        }

        window.present(gpu.getFramebuffer());
        Window::sleepMs(1);
    }

    window.shutdown();
    return 0;
}

} // namespace

int main(int argc, char* argv[]) {
    bool demoMode = false;
    bool hasIwadArg = false;
    int maxFrames = -1;
    std::string capturePath;
    int captureFrame = 5;

    std::vector<std::string> doomArgs;
    doomArgs.push_back((argc > 0 && argv[0]) ? argv[0] : "SoftwareGPU");

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--demo") {
            demoMode = true;
        } else if (arg == "--max-frames" && i + 1 < argc) {
            maxFrames = std::atoi(argv[++i]);
        } else if (arg == "--capture" && i + 1 < argc) {
            capturePath = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                captureFrame = std::atoi(argv[++i]);
            }
        } else {
            if (arg == "-iwad") {
                hasIwadArg = true;
            }
            doomArgs.push_back(arg);
        }
    }

    std::string foundIwad = findDefaultIwad(argc > 0 ? argv[0] : nullptr);

    if (demoMode) {
        return runStandaloneDemo(foundIwad);
    }

    if (!hasIwadArg) {
        if (foundIwad.empty()) {
            std::cerr << "SoftwareGPU: DOOM.WAD not found (expected game/doom/DOOM.WAD).\n"
                      << "Pass -iwad <path/to/DOOM.WAD> to boot DOOM, or falling back to --demo.\n";
            return runStandaloneDemo({});
        }
        doomArgs.push_back("-iwad");
        doomArgs.push_back(foundIwad);
    }

    if (!capturePath.empty()) {
        sgpuDoomSetDebugCapturePath(capturePath.c_str(), captureFrame);
    }

    std::cout << "=========================================\n"
              << " SoftwareGPU - CPU Rasterizer + DOOM\n"
              << "=========================================\n"
              << "Controls:\n"
              << "  [Arrows / WASD] Move / Turn / Strafe\n"
              << "  [Ctrl / F]      Fire\n"
              << "  [Space / E]     Use / Open doors\n"
              << "  [Shift]         Run\n"
              << "  [Enter / Esc]   Menu\n"
              << "  [Tab]           Automap\n"
              << "  [`]             Toggle wireframe\n"
              << "  [V]             Toggle depth buffer view\n"
              << "  [B]             Toggle SoftwareGPU / vanilla DOOM renderer\n"
              << "-----------------------------------------\n";

    std::vector<char*> cArgs;
    cArgs.reserve(doomArgs.size() + 1);
    for (auto& s : doomArgs) {
        cArgs.push_back(s.data());
    }
    cArgs.push_back(nullptr);

    std::atexit(sgpuDoomShutdown);
    doomgeneric_Create(static_cast<int>(doomArgs.size()), cArgs.data());

    int ticks = 0;
    while (sgpuDoomIsRunning()) {
        doomgeneric_Tick();
        ++ticks;
        if (maxFrames > 0 && ticks >= maxFrames) {
            break;
        }
    }

    sgpuDoomShutdown();
    return 0;
}
