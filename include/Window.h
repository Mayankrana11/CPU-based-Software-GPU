/*
 * File: Window.h
 *
 * Purpose:
 * Wraps SDL2 window creation, input/quit event polling, and streaming texture
 * presentation of SoftwareGPU's CPU framebuffer.
 *
 * Responsibilities:
 * - Initialize and shut down SDL2 video (using SDL_SetMainReady).
 * - Own the SDL_Window, SDL_Renderer, and ARGB8888 streaming SDL_Texture.
 * - Upload a completed Framebuffer and present it to the window.
 * - Poll SDL events and forward key press/release events via a callback.
 * - Provide millisecond timing and sleep helpers.
 *
 * Interfaces and dependencies:
 * - Depends on Framebuffer.h and <cstdint>/<functional>/<string>.
 * - Forward-declares SDL types so SDL headers do not leak into callers.
 *
 * Implementation work belonging here:
 * - Class declaration and non-copyable ownership semantics; SDL2 calls live
 *   in src/platform/Window.cpp.
 *
 * Work belonging elsewhere:
 * - All rendering, rasterization, and depth testing belong in SoftwareGPU.
 *   SDL2 is strictly used for presentation and platform events.
 *
 * Invariants:
 * - Safe to call shutdown() multiple times or on an uninitialized Window.
 * - The streaming texture matches the framebuffer dimensions (fbWidth x fbHeight)
 *   and is scaled to the window dimensions (winWidth x winHeight) on present.
 */

// Ensure this header is only included once per translation unit.
#pragma once

// Framebuffer type presented by Window::present.
#include "Framebuffer.h"
// Fixed-width integer types (int32_t, uint32_t).
#include <cstdint>
// std::function for the keyboard event callback.
#include <functional>
// std::string for window title text.
#include <string>

// Forward declaration of SDL_Window to avoid exposing SDL2 headers to callers.
struct SDL_Window;
// Forward declaration of SDL_Renderer to avoid exposing SDL2 headers to callers.
struct SDL_Renderer;
// Forward declaration of SDL_Texture to avoid exposing SDL2 headers to callers.
struct SDL_Texture;

// Non-copyable RAII wrapper around an SDL2 window, renderer, and streaming texture.
class Window {
// Public lifecycle, event polling, presentation, and timing API.
public:
    // Callback invoked on key press (pressed = true) and release (pressed = false).
    using KeyCallback = std::function<void(int32_t sdlKeycode, bool pressed)>;

    // Default constructor creating an uninitialized, closed window handle.
    Window() = default;
    // Destructor that releases any active SDL2 resources via shutdown().
    ~Window();

    // Deleted copy constructor to enforce unique ownership of SDL2 handles.
    Window(const Window&) = delete;
    // Deleted copy assignment operator to prevent double-free of SDL2 handles.
    Window& operator=(const Window&) = delete;

    // Initialize SDL2 video, create the window/renderer, and allocate the streaming texture.
    bool init(const std::string& title, int winWidth, int winHeight,
              int fbWidth, int fbHeight, bool resizable = true); // fb* sets upload texture size.
    // Destroy the SDL2 texture, renderer, and window, and quit SDL video if initialized.
    void shutdown();

    // Return true while the window has been initialized and has not been closed.
    bool isOpen() const { return m_open; }
    // Mark the window as closed so the caller's main loop can exit cleanly.
    void close() { m_open = false; }

    // Update the OS window title bar string.
    void setTitle(const std::string& title);
    // Drain pending SDL events, handling quit requests and forwarding key events to onKey.
    void pollEvents(const KeyCallback& onKey = nullptr);
    // Upload fb's ARGB8888 pixels to the streaming texture and present them to the window.
    void present(const Framebuffer& fb);

    // Return elapsed milliseconds since SDL initialization.
    static uint32_t getTicksMs();
    // Pause the current thread for the specified duration in milliseconds.
    static void sleepMs(uint32_t ms);

// Owned SDL2 pointers, streaming texture dimensions, and lifecycle flags.
private:
    // Owned native SDL2 window handle.
    SDL_Window* m_window = nullptr;
    // Owned SDL2 2D renderer used solely to blit the streaming texture.
    SDL_Renderer* m_renderer = nullptr;
    // Owned ARGB8888 streaming texture updated from the CPU framebuffer each frame.
    SDL_Texture* m_texture = nullptr;
    // Width of the streaming texture in pixels (matches framebuffer width).
    int m_fbWidth = 0;
    // Height of the streaming texture in pixels (matches framebuffer height).
    int m_fbHeight = 0;
    // Tracks whether this Window instance successfully called SDL_InitSubSystem/SDL_Init.
    bool m_sdlInitialized = false;
    // Tracks whether the window is currently open.
    bool m_open = false;
}; // class Window
