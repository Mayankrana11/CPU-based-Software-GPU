/*
 * File: Window.cpp
 *
 * Purpose:
 * Implements the SDL2 platform wrapper for displaying SoftwareGPU's CPU
 * framebuffer and polling keyboard/window events.
 *
 * Responsibilities:
 * - Call SDL_SetMainReady() and SDL_Init(SDL_INIT_VIDEO) safely.
 * - Create the SDL window, renderer (with software renderer fallback if no
 *   accelerated driver is available), and streaming ARGB8888 texture.
 * - Upload Framebuffer::getData() to the streaming texture and present it.
 * - Dispatch SDL_QUIT and SDL_KEYDOWN/SDL_KEYUP events.
 * - Release all SDL resources cleanly on shutdown.
 *
 * Interfaces and dependencies:
 * - Implements Window declared in include/Window.h.
 * - Links against SDL2 (without SDL2main; SDL_MAIN_HANDLED is defined by CMake).
 *
 * Implementation work belonging here:
 * - SDL2 lifecycle, event loop, and texture upload.
 *
 * Work belonging elsewhere:
 * - No triangle drawing, line drawing, or shading may be performed with SDL2.
 *
 * Invariants:
 * - Pixel format is SDL_PIXELFORMAT_ARGB8888 with pitch = fbWidth * 4 bytes,
 *   matching Framebuffer's 0xAARRGGBB uint32_t layout.
 */

#include "Window.h"
#include <SDL.h>
#include <iostream>

Window::~Window() {
    shutdown();
}

bool Window::init(const std::string& title, int winWidth, int winHeight,
                  int fbWidth, int fbHeight, bool resizable) {
    shutdown();

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::cerr << "Window: SDL_Init failed: " << SDL_GetError() << "\n";
        return false;
    }
    m_sdlInitialized = true;

    Uint32 flags = SDL_WINDOW_SHOWN;
    if (resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }

    m_window = SDL_CreateWindow(title.c_str(),
                                SDL_WINDOWPOS_CENTERED,
                                SDL_WINDOWPOS_CENTERED,
                                winWidth, winHeight, flags);
    if (!m_window) {
        std::cerr << "Window: SDL_CreateWindow failed: " << SDL_GetError() << "\n";
        shutdown();
        return false;
    }

    // Try accelerated presentation first; fall back to software if unavailable (e.g. headless/VM).
    m_renderer = SDL_CreateRenderer(m_window, -1, SDL_RENDERER_ACCELERATED);
    if (!m_renderer) {
        m_renderer = SDL_CreateRenderer(m_window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!m_renderer) {
        std::cerr << "Window: SDL_CreateRenderer failed: " << SDL_GetError() << "\n";
        shutdown();
        return false;
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0"); // Crisp nearest-neighbor scaling
    m_texture = SDL_CreateTexture(m_renderer,
                                  SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_STREAMING,
                                  fbWidth, fbHeight);
    if (!m_texture) {
        std::cerr << "Window: SDL_CreateTexture failed: " << SDL_GetError() << "\n";
        shutdown();
        return false;
    }

    m_fbWidth = fbWidth;
    m_fbHeight = fbHeight;
    m_open = true;
    return true;
}

void Window::shutdown() {
    m_open = false;
    if (m_texture) {
        SDL_DestroyTexture(m_texture);
        m_texture = nullptr;
    }
    if (m_renderer) {
        SDL_DestroyRenderer(m_renderer);
        m_renderer = nullptr;
    }
    if (m_window) {
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
    }
    if (m_sdlInitialized) {
        SDL_Quit();
        m_sdlInitialized = false;
    }
    m_fbWidth = 0;
    m_fbHeight = 0;
}

void Window::setTitle(const std::string& title) {
    if (m_window) {
        SDL_SetWindowTitle(m_window, title.c_str());
    }
}

void Window::pollEvents(const KeyCallback& onKey) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_QUIT) {
            m_open = false;
        } else if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) {
            if (!event.key.repeat && onKey) {
                onKey(static_cast<int32_t>(event.key.keysym.sym), event.type == SDL_KEYDOWN);
            }
        }
    }
}

void Window::present(const Framebuffer& fb) {
    if (!m_renderer || !m_texture || !m_open) return;
    if (fb.getWidth() != m_fbWidth || fb.getHeight() != m_fbHeight) return;

    SDL_UpdateTexture(m_texture, nullptr, fb.getData(), m_fbWidth * static_cast<int>(sizeof(uint32_t)));
    SDL_RenderClear(m_renderer);
    SDL_RenderCopy(m_renderer, m_texture, nullptr, nullptr);
    SDL_RenderPresent(m_renderer);
}

uint32_t Window::getTicksMs() {
    return SDL_GetTicks();
}

void Window::sleepMs(uint32_t ms) {
    SDL_Delay(ms);
}
