/*
 * File: GPU.h
 *
 * Purpose:
 * Declares the high-level SoftwareGPU pipeline coordinator that connects
 * vertex shading, frustum clipping, perspective divide, viewport mapping,
 * rasterization, and framebuffer storage.
 *
 * Responsibilities:
 * - Own the Framebuffer and Rasterizer instances.
 * - Track active Viewport, RasterState, Uniforms, and shader callbacks.
 * - Accept submitted triangles, quads, and fullscreen 2D textured quads.
 * - Track simple per-frame draw statistics (triangles submitted / rasterized).
 * - Expose the completed Framebuffer for presentation.
 *
 * Interfaces and dependencies:
 * - Depends on Framebuffer.h, Rasterizer.h, Shader.h, Vertex.h.
 * - Completely independent of SDL2 and DOOM headers.
 *
 * Implementation work belonging here:
 * - Public API declarations and lightweight state accessors.
 * - Pipeline execution lives in src/gpu/GPU.cpp.
 *
 * Work belonging elsewhere:
 * - Pixel-level rasterization belongs in Rasterizer.
 * - Windowing and presentation belong in Window.
 *
 * Invariants:
 * - Viewport defaults to the full framebuffer dimensions.
 * - Vertex/fragment shaders default to defaultVertexShader/defaultFragmentShader.
 */

// Ensure this header is only included once per translation unit.
#pragma once

// Owned CPU framebuffer storing colour and depth buffers.
#include "Framebuffer.h"
// Rasterizer, Viewport, and RasterState used by the pipeline.
#include "Rasterizer.h"
// Uniforms, shader function types, and default shaders.
#include "Shader.h"
// Vertex, ClipVertex, and ScreenVertex types.
#include "Vertex.h"
// Fixed-width integer type uint32_t for colours and counters.
#include <cstdint>

// SoftwareGPU core namespace.
namespace sgpu {

// Lightweight counters tracking triangle throughput within a single frame.
struct FrameStats {
    // Total triangles passed to drawTriangle (or split from quads).
    uint32_t trianglesSubmitted = 0;
    // Submitted triangles completely discarded by frustum clipping.
    uint32_t trianglesClippedOut = 0;
    // Post-clip triangles forwarded to the rasterizer.
    uint32_t trianglesRasterized = 0;
}; // struct FrameStats

// High-level software rendering pipeline coordinating shaders, clipping, and rasterization.
class GPU {
// Public pipeline lifecycle, state management, draw, and inspection API.
public:
    // Construct the GPU with a framebuffer and default viewport of width x height.
    GPU(int width, int height);

    // Clear the entire colour buffer and depth buffer (defaulting to far plane 1.0).
    void clear(uint32_t colour, float depth = 1.0f);
    // Clear colour and depth inside the rectangular region (x, y, w, h).
    void clearRect(int x, int y, int w, int h, uint32_t colour, float depth = 1.0f);
    // Clear only the depth buffer to the specified depth value.
    void clearDepth(float depth = 1.0f);

    // Update the active viewport mapping and scissor rectangle in pixel coordinates.
    void setViewport(int x, int y, int width, int height);
    // Return a read-only reference to the currently active viewport.
    const Viewport& getViewport() const { return m_viewport; }

    // Replace the active fixed-function rasterization state.
    void setRasterState(const RasterState& state) { m_state = state; }
    // Return a mutable reference to the active rasterization state for in-place edits.
    RasterState& getRasterState() { return m_state; }

    // Replace the active shader uniform block.
    void setUniforms(const Uniforms& uniforms) { m_uniforms = uniforms; }
    // Return a mutable reference to the active uniform block for in-place edits.
    Uniforms& getUniforms() { return m_uniforms; }

    // Bind a custom vertex shader, falling back to defaultVertexShader if null.
    void setVertexShader(VertexShaderFn fn) { m_vertexShader = fn ? fn : defaultVertexShader; }
    // Bind a custom fragment shader, falling back to defaultFragmentShader if null.
    void setFragmentShader(FragmentShaderFn fn) { m_fragmentShader = fn ? fn : defaultFragmentShader; }

    // Zero out all per-frame triangle counters.
    void resetStats() { m_stats = {}; }
    // Return a read-only reference to the accumulated frame statistics.
    const FrameStats& getStats() const { return m_stats; }

    // Shade, clip, viewport-map, and rasterize a single 3D triangle.
    void drawTriangle(const Vertex& v0, const Vertex& v1, const Vertex& v2);
    // Submit a 4-vertex quad as two triangles through the full pipeline.
    void drawQuad(const Vertex& v0, const Vertex& v1, const Vertex& v2, const Vertex& v3);

    // Draws an already-screen-aligned 2D textured quad through the rasterizer.
    void drawTexturedQuad2D(const RgbaTexture& tex, int x, int y, int w, int h);

    // Return a mutable reference to the owned framebuffer.
    Framebuffer& getFramebuffer() { return m_framebuffer; }
    // Return a read-only reference to the owned framebuffer for presentation.
    const Framebuffer& getFramebuffer() const { return m_framebuffer; }

// Internal viewport conversion helper and owned pipeline state.
private:
    // Perform perspective divide and map a clip-space vertex into screen coordinates.
    ScreenVertex toScreen(const ClipVertex& cv) const;

    // Owned colour and depth framebuffer.
    Framebuffer m_framebuffer;
    // Owned triangle and line rasterizer.
    Rasterizer m_rasterizer;
    // Active viewport rectangle.
    Viewport m_viewport;
    // Active depth, culling, and wireframe settings.
    RasterState m_state;
    // Active uniform parameters passed to vertex and fragment shaders.
    Uniforms m_uniforms;
    // Currently bound vertex shader callback.
    VertexShaderFn m_vertexShader = defaultVertexShader;
    // Currently bound fragment shader callback.
    FragmentShaderFn m_fragmentShader = defaultFragmentShader;
    // Accumulated statistics for the current frame.
    FrameStats m_stats;
}; // class GPU

} // namespace sgpu
