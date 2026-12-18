/*
 * File: Framebuffer.cpp
 *
 * Purpose:
 * Implements the CPU framebuffer colour and depth buffer operations.
 *
 * Responsibilities:
 * - Allocate and resize contiguous ARGB8888 colour and float depth storage.
 * - Clear full buffers or clamped rectangular sub-regions.
 * - Perform safe bounds-checked colour and depth reads/writes.
 *
 * Interfaces and dependencies:
 * - Implements Framebuffer declared in include/Framebuffer.h.
 *
 * Implementation work belonging here:
 * - Memory layout (row-major: y * width + x) and boundary checks.
 *
 * Work belonging elsewhere:
 * - Scan conversion, blending/shading, and presentation belong in Rasterizer,
 *   Shader, and Window.
 *
 * Invariants:
 * - Out-of-bounds writes are ignored; out-of-bounds reads return 0xFF000000
 *   for colour and 1.0f (far) for depth.
 */

#include "Framebuffer.h" // Declares the Framebuffer class and its public API.
#include <algorithm> // Provides std::max, std::min, and std::fill.
#include <cstddef> // Provides size_t and std::ptrdiff_t for safe buffer indexing.

// Construct a framebuffer with non-negative dimensions, cleared to opaque black and far depth.
Framebuffer::Framebuffer(int width, int height)
    : m_width(std::max(0, width)), // Clamp negative width to 0.
      m_height(std::max(0, height)), // Clamp negative height to 0.
      m_pixels(static_cast<size_t>(m_width) * static_cast<size_t>(m_height), 0xFF000000u), // Allocate ARGB8888 colour buffer filled with opaque black.
      m_depth(static_cast<size_t>(m_width) * static_cast<size_t>(m_height), 1.0f) {} // Allocate depth buffer initialized to 1.0 (far plane).

// Resize both colour and depth buffers and reset all elements to defaults.
void Framebuffer::resize(int width, int height) {
    m_width = std::max(0, width); // Clamp new width to at least 0.
    m_height = std::max(0, height); // Clamp new height to at least 0.
    const size_t count = static_cast<size_t>(m_width) * static_cast<size_t>(m_height); // Compute total pixel count in 64-bit-safe size_t.
    m_pixels.assign(count, 0xFF000000u); // Reallocate/reset colour buffer to opaque black.
    m_depth.assign(count, 1.0f); // Reallocate/reset depth buffer to far depth (1.0).
}

// Clear both the colour and depth buffers to the specified values.
void Framebuffer::clear(uint32_t colour, float depth) {
    clearColor(colour); // Fill the entire colour buffer.
    clearDepth(depth); // Fill the entire depth buffer.
}

// Fill the entire colour buffer with a single ARGB8888 value.
void Framebuffer::clearColor(uint32_t colour) {
    std::fill(m_pixels.begin(), m_pixels.end(), colour); // Write colour to every pixel.
}

// Fill the entire depth buffer with a single float depth value.
void Framebuffer::clearDepth(float depth) {
    std::fill(m_depth.begin(), m_depth.end(), depth); // Write depth to every sample.
}

// Clear a rectangular region of both colour and depth buffers, clamped to framebuffer bounds.
void Framebuffer::clearRect(int x, int y, int w, int h, uint32_t colour, float depth) {
    int x0 = std::max(0, x); // Clamp left edge to 0.
    int y0 = std::max(0, y); // Clamp top edge to 0.
    int x1 = std::min(m_width, x + w); // Clamp exclusive right edge to framebuffer width.
    int y1 = std::min(m_height, y + h); // Clamp exclusive bottom edge to framebuffer height.
    if (x0 >= x1 || y0 >= y1) return; // Nothing to clear if the clipped rectangle is empty.

    for (int py = y0; py < y1; ++py) { // Iterate over each visible scanline in the rectangle.
        size_t row = static_cast<size_t>(py) * static_cast<size_t>(m_width); // Compute linear start index of scanline py.
        std::fill(m_pixels.begin() + static_cast<std::ptrdiff_t>(row + x0), // Start of the row's colour span.
                  m_pixels.begin() + static_cast<std::ptrdiff_t>(row + x1), // End of the row's colour span.
                  colour); // Clear colour for the span.
        std::fill(m_depth.begin() + static_cast<std::ptrdiff_t>(row + x0), // Start of the row's depth span.
                  m_depth.begin() + static_cast<std::ptrdiff_t>(row + x1), // End of the row's depth span.
                  depth); // Clear depth for the span.
    }
}

// Write an ARGB8888 colour at (x, y), silently ignoring out-of-bounds coordinates.
void Framebuffer::setPixel(int x, int y, uint32_t colour) {
    if (x < 0 || x >= m_width || y < 0 || y >= m_height) return; // Reject coordinates outside the buffer.
    m_pixels[static_cast<size_t>(y) * static_cast<size_t>(m_width) + static_cast<size_t>(x)] = colour; // Store pixel in row-major order.
}

// Read the ARGB8888 colour at (x, y), returning opaque black if out of bounds.
uint32_t Framebuffer::getPixel(int x, int y) const {
    if (x < 0 || x >= m_width || y < 0 || y >= m_height) return 0xFF000000u; // Return opaque black for out-of-bounds reads.
    return m_pixels[static_cast<size_t>(y) * static_cast<size_t>(m_width) + static_cast<size_t>(x)]; // Fetch pixel in row-major order.
}

// Write a palette-indexed colour at (x, y), defaulting to opaque black if the index is invalid.
void Framebuffer::setPixelPaletted(int x, int y, uint8_t index, const std::vector<uint32_t>& palette) {
    if (x < 0 || x >= m_width || y < 0 || y >= m_height) return; // Reject coordinates outside the buffer.
    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(m_width) + static_cast<size_t>(x); // Compute flat row-major pixel index.
    if (index >= palette.size()) { // Guard against palette index out of range.
        m_pixels[idx] = 0xFF000000u; // Fall back to opaque black.
        return; // Exit early after writing fallback colour.
    }
    m_pixels[idx] = palette[index]; // Look up palette colour and write it to the framebuffer.
}

// Read the depth value at (x, y), returning 1.0 (far) if out of bounds.
float Framebuffer::getDepth(int x, int y) const {
    if (x < 0 || x >= m_width || y < 0 || y >= m_height) return 1.0f; // Return far depth for out-of-bounds reads.
    return m_depth[static_cast<size_t>(y) * static_cast<size_t>(m_width) + static_cast<size_t>(x)]; // Fetch depth in row-major order.
}

// Write a depth value at (x, y), silently ignoring out-of-bounds coordinates.
void Framebuffer::setDepth(int x, int y, float depth) {
    if (x < 0 || x >= m_width || y < 0 || y >= m_height) return; // Reject coordinates outside the buffer.
    m_depth[static_cast<size_t>(y) * static_cast<size_t>(m_width) + static_cast<size_t>(x)] = depth; // Store depth in row-major order.
}

// Check whether the candidate depth is strictly closer (smaller) than the stored depth at (x, y).
bool Framebuffer::testDepth(int x, int y, float depth) const {
    if (x < 0 || x >= m_width || y < 0 || y >= m_height) return false; // Fail depth test for out-of-bounds coordinates.
    return depth < m_depth[static_cast<size_t>(y) * static_cast<size_t>(m_width) + static_cast<size_t>(x)]; // Pass if strictly closer.
}

// Perform a less-than depth test at (x, y) and update the stored depth when it passes.
bool Framebuffer::testAndSetDepth(int x, int y, float depth) {
    if (x < 0 || x >= m_width || y < 0 || y >= m_height) return false; // Fail depth test for out-of-bounds coordinates.
    float& cur = m_depth[static_cast<size_t>(y) * static_cast<size_t>(m_width) + static_cast<size_t>(x)]; // Reference the currently stored depth.
    if (depth < cur) { // Check if the incoming fragment is strictly closer.
        cur = depth; // Update the depth buffer with the new closer depth.
        return true; // Report that the depth test passed.
    }
    return false; // Report that the depth test failed.
}
