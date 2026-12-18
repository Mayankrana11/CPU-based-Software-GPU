/*
 * File: Framebuffer.h
 *
 * Purpose:
 * Stores the CPU-side colour image and depth buffer produced by SoftwareGPU.
 *
 * Responsibilities:
 * - Store colour pixels in ARGB8888 format (0xAARRGGBB).
 * - Store per-pixel floating-point depth values.
 * - Clear colour and/or depth buffers (full or rectangular viewport).
 * - Provide bounds-checked pixel and depth read/write helpers.
 * - Expose raw contiguous buffers for SDL2 upload and rasterizer inner loops.
 *
 * Interfaces and dependencies:
 * - Depends only on <vector> and <cstdint>.
 * - Completely independent of SDL2.
 *
 * Implementation work belonging here:
 * - Buffer allocation, resizing, clearing, and bounds-checked accessors.
 *
 * Work belonging elsewhere:
 * - Triangle rasterization belongs in Rasterizer.
 * - Texture upload and window presentation belong in Window.
 *
 * Invariants:
 * - Width and height are clamped to >= 0; empty buffers are safely ignored.
 * - Depth convention: [0.0, 1.0], where 0.0 is near and 1.0 is far.
 *   Closer fragments pass when newDepth < currentDepth.
 */

// Ensure this header is only included once per translation unit.
#pragma once

// Contiguous storage container for pixel and depth arrays.
#include <vector>
// Fixed-width integer types (uint8_t, uint32_t).
#include <cstdint>

// Owns the CPU-side ARGB8888 colour buffer and floating-point depth buffer.
class Framebuffer {
// Public framebuffer construction, clearing, and pixel/depth access API.
public:
    // Allocate a framebuffer of the requested width and height in pixels.
    Framebuffer(int width, int height);

    // Reallocate colour and depth storage to match new dimensions (clamped >= 0).
    void resize(int width, int height);

    // Fill both the colour buffer and depth buffer (defaulting to far plane 1.0).
    void clear(uint32_t colour, float depth = 1.0f);
    // Fill every pixel in the colour buffer with the given ARGB8888 colour.
    void clearColor(uint32_t colour);
    // Fill every entry in the depth buffer with the given depth value.
    void clearDepth(float depth = 1.0f);
    // Clear colour and depth within a clipped rectangular region (x, y, w, h).
    void clearRect(int x, int y, int w, int h, uint32_t colour, float depth = 1.0f);

    // Write an ARGB8888 colour at (x, y) if inside framebuffer bounds.
    void setPixel(int x, int y, uint32_t colour);
    // Read the ARGB8888 colour at (x, y), returning 0 if out of bounds.
    uint32_t getPixel(int x, int y) const;

    // Resolve an 8-bit index to ARGB8888 using the provided palette.
    void setPixelPaletted(int x, int y, uint8_t index, const std::vector<uint32_t>& palette);

    // Read the stored depth value at (x, y).
    float getDepth(int x, int y) const;
    // Write a depth value at (x, y) if inside framebuffer bounds.
    void setDepth(int x, int y, float depth);
    // Return true if depth is strictly closer than the stored depth at (x, y).
    bool testDepth(int x, int y, float depth) const;
    // Test depth at (x, y); if closer, update stored depth and return true.
    bool testAndSetDepth(int x, int y, float depth);

    // Return the framebuffer width in pixels.
    int getWidth() const { return m_width; }
    // Return the framebuffer height in pixels.
    int getHeight() const { return m_height; }
    // Return a read-only pointer to the contiguous ARGB8888 pixel buffer.
    const uint32_t* getData() const { return m_pixels.data(); }
    // Return a writable pointer to the contiguous ARGB8888 pixel buffer.
    uint32_t* getMutableData() { return m_pixels.data(); }
    // Return a read-only pointer to the contiguous float depth buffer.
    const float* getDepthData() const { return m_depth.data(); }
    // Return a writable pointer to the contiguous float depth buffer.
    float* getMutableDepthData() { return m_depth.data(); }

// Internal framebuffer dimensions and backing storage.
private:
    // Current width of the framebuffer in pixels.
    int m_width;
    // Current height of the framebuffer in pixels.
    int m_height;
    // Row-major colour pixels packed as 0xAARRGGBB.
    std::vector<uint32_t> m_pixels;
    // Row-major per-pixel depth values in [0.0, 1.0].
    std::vector<float> m_depth;
}; // class Framebuffer
