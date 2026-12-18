/*
 * File: Rasterizer.h
 *
 * Purpose:
 * Declares the CPU triangle and line rasterizer used by SoftwareGPU.
 *
 * Responsibilities:
 * - Rasterize filled screen-space triangles using incremental edge functions.
 * - Perform perspective-correct interpolation of UVs, colour, and light.
 * - Apply viewport scissor clamping, face culling, early-Z depth testing, and
 *   optional depth writing.
 * - Invoke the CPU fragment shader for visible fragments and write passing
 *   pixels to the Framebuffer.
 * - Draw wireframe triangle outlines and 2D debug lines (Bresenham).
 *
 * Interfaces and dependencies:
 * - Depends on Framebuffer.h, Vertex.h, Shader.h.
 * - Completely independent of SDL2.
 *
 * Implementation work belonging here:
 * - Declarations for Viewport, CullMode, RasterState, and Rasterizer.
 *
 * Work belonging elsewhere:
 * - Vertex transformation, frustum clipping, and perspective divide belong in
 *   GPU.
 *
 * Invariants:
 * - Screen space is Y-down: (0, 0) is top-left. A CCW triangle in Y-up NDC has
 *   negative signed 2D area in screen space.
 * - Depth convention: [0, 1], 0 = near, 1 = far; closer passes (d < current).
 */

// Ensure this header is only included once per translation unit.
#pragma once

// Framebuffer target for writing colour pixels and testing/updating depth.
#include "Framebuffer.h"
// ScreenVertex definition for post-viewport triangle corners.
#include "Vertex.h"
// Uniforms and FragmentShaderFn passed into triangle rasterization.
#include "Shader.h"
// Fixed-width integer type uint32_t for packed ARGB8888 colours.
#include <cstdint>

// SoftwareGPU core namespace.
namespace sgpu {

// Axis-aligned rectangular scissor/viewport region in framebuffer pixel coordinates.
struct Viewport {
    // Left edge X coordinate of the viewport in pixels.
    int x = 0;
    // Top edge Y coordinate of the viewport in pixels.
    int y = 0;
    // Width of the viewport in pixels.
    int width = 0;
    // Height of the viewport in pixels.
    int height = 0;
}; // struct Viewport

// Selects which triangle winding orientation is discarded before rasterization.
enum class CullMode {
    // Draw both front- and back-facing triangles.
    None,
    // Discard back-facing triangles.
    Back,
    // Discard front-facing triangles.
    Front
}; // enum class CullMode

// Fixed-function rasterization configuration applied to draw calls.
struct RasterState {
    // Enable per-pixel depth comparison against the framebuffer's depth buffer.
    bool depthTest = true;
    // Allow passing fragments to overwrite the stored depth buffer value.
    bool depthWrite = true;
    // Face-culling policy, defaulting to back-face culling.
    CullMode cullMode = CullMode::Back;
    // When true, outline triangles with lines instead of filling their interior.
    bool wireframe = false;
    // Packed ARGB8888 colour used for wireframe edges (opaque bright green-cyan).
    uint32_t wireframeColor = 0xFF00FF66u;
}; // struct RasterState

// Stateless CPU rasterizer converting screen-space primitives into framebuffer pixels.
class Rasterizer {
// Public primitive drawing entry points.
public:
    // Rasterize a single screen-space triangle into fb, clipped to viewport vp.
    void drawTriangle(Framebuffer& fb,               // Target colour/depth framebuffer.
                      const Viewport& vp,            // Active viewport scissor rectangle.
                      const ScreenVertex& v0,        // First triangle vertex in screen space.
                      const ScreenVertex& v1,        // Second triangle vertex in screen space.
                      const ScreenVertex& v2,        // Third triangle vertex in screen space.
                      const RasterState& state,      // Depth, culling, and wireframe settings.
                      const Uniforms& uniforms,      // Shared shader uniform state.
                      FragmentShaderFn fragmentShader) const; // Fragment shader callback.

    // Draw a 2D line segment from (x0, y0) to (x1, y1) inside vp using Bresenham's algorithm.
    void drawLine(Framebuffer& fb,                   // Target colour framebuffer.
                  const Viewport& vp,                // Active viewport scissor rectangle.
                  int x0, int y0,                    // Start pixel coordinates.
                  int x1, int y1,                    // End pixel coordinates.
                  uint32_t colour) const;            // Packed ARGB8888 line colour.
}; // class Rasterizer

} // namespace sgpu
