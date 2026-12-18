/*
 * File: test_depth_buffer.cpp
 *
 * Purpose:
 * Deterministic unit tests verifying depth-buffer visibility ordering across
 * both draw orders and verifying that clearing resets depth state.
 *
 * Responsibilities:
 * - Draw a near triangle and a far triangle in far-then-near order; confirm
 *   the near triangle wins.
 * - Draw the same triangles in near-then-far order; confirm the near triangle
 *   still wins.
 * - Confirm alpha-tested discarded fragments do not overwrite the depth buffer.
 *
 * Expected results:
 * - Prints "test_depth_buffer: ALL PASSED" and exits 0.
 */

#include "Framebuffer.h" // Color and depth buffer storage.
#include "Rasterizer.h" // Triangle rasterizer and default fragment shader.
#include "Texture.h" // IndexedTexture for testing alpha-tested transparent texels.

#include <cassert> // Runtime assertion macro for verifying pixel/depth results.
#include <iostream> // std::cout for printing test completion status.
#include <vector> // std::vector for the 256-entry dummy palette.

// Helper that draws a screen-space quad covering [10, 50] x [10, 50] at a constant depth.
static void drawQuadAtDepth(Framebuffer& fb, const sgpu::Rasterizer& r,
                            float depth, const sgpu::Vec4& color,
                            const sgpu::Uniforms& u) {
    sgpu::Viewport vp{0, 0, fb.getWidth(), fb.getHeight()}; // Match viewport to full framebuffer bounds.
    sgpu::RasterState rs; // Default rasterizer state.
    rs.cullMode = sgpu::CullMode::None; // Disable backface culling for both triangles.
    rs.depthTest = true; // Enable depth-buffer comparison (closer fragment wins).
    rs.depthWrite = true; // Allow passing fragments to update the depth buffer.

    sgpu::ScreenVertex v0{10, 10, depth, 1.0f, {0, 0}, color, 1.0f}; // Top-left corner at given depth.
    sgpu::ScreenVertex v1{10, 50, depth, 1.0f, {0, 1}, color, 1.0f}; // Bottom-left corner at given depth.
    sgpu::ScreenVertex v2{50, 50, depth, 1.0f, {1, 1}, color, 1.0f}; // Bottom-right corner at given depth.
    sgpu::ScreenVertex v3{50, 10, depth, 1.0f, {1, 0}, color, 1.0f}; // Top-right corner at given depth.
    r.drawTriangle(fb, vp, v0, v1, v2, rs, u, sgpu::defaultFragmentShader); // Rasterize lower-left triangle of quad.
    r.drawTriangle(fb, vp, v0, v2, v3, rs, u, sgpu::defaultFragmentShader); // Rasterize upper-right triangle of quad.
}

// Entry point that verifies depth ordering independence and alpha-test depth suppression.
int main() {
    Framebuffer fb(64, 64); // Allocate a 64x64 framebuffer.
    sgpu::Rasterizer r; // Instantiate the CPU rasterizer.
    sgpu::Uniforms u; // Untextured uniforms using flat vertex colors.

    // Order 1: far (blue, 0.8) then near (red, 0.2) -> red wins.
    fb.clear(0xFF000000u, 1.0f); // Clear color to black and depth to far plane (1.0).
    drawQuadAtDepth(fb, r, 0.8f, {0, 0, 1, 1}, u); // Draw farther blue quad at depth 0.8.
    drawQuadAtDepth(fb, r, 0.2f, {1, 0, 0, 1}, u); // Draw nearer red quad at depth 0.2 (overwrites blue).
    assert(fb.getPixel(30, 30) == 0xFFFF0000u); // Center pixel must show the nearer red quad.

    // Order 2: near (red, 0.2) then far (blue, 0.8) -> red still wins.
    fb.clear(0xFF000000u, 1.0f); // Reset color and depth buffer before reversing draw order.
    drawQuadAtDepth(fb, r, 0.2f, {1, 0, 0, 1}, u); // Draw nearer red quad at depth 0.2 first.
    drawQuadAtDepth(fb, r, 0.8f, {0, 0, 1, 1}, u); // Draw farther blue quad at depth 0.8 (rejected by depth test).
    assert(fb.getPixel(30, 30) == 0xFFFF0000u); // Center pixel must remain red.

    // Alpha-tested fully transparent near quad must NOT write depth.
    IndexedTexture transTex; // Texture with explicit per-texel opacity mask.
    transTex.setData(2, 2, {0, 0, 0, 0}, {0, 0, 0, 0}); // 2x2 palette indices (0) and all-zero (transparent) opacity mask.
    std::vector<uint32_t> pal(256, 0xFF00FF00u); // Dummy 256-entry green palette.
    sgpu::Uniforms tu; // Uniforms for alpha-tested textured draw.
    tu.indexedTex = &transTex; // Bind the fully transparent texture.
    tu.palette = pal.data(); // Bind the dummy palette.
    tu.alphaTest = true; // Enable alpha testing so transparent texels are discarded.

    fb.clear(0xFF000000u, 1.0f); // Clear color and depth before alpha-test check.
    drawQuadAtDepth(fb, r, 0.1f, {1, 1, 1, 1}, tu); // Draw transparent quad very close (depth 0.1).
    assert(fb.getDepth(30, 30) == 1.0f); // Depth must remain untouched at 1.0 because fragment was discarded.
    drawQuadAtDepth(fb, r, 0.5f, {0, 1, 0, 1}, u); // Draw opaque green quad behind it at depth 0.5.
    assert(fb.getPixel(30, 30) == 0xFF00FF00u); // Green quad must pass depth test and appear at center.

    std::cout << "test_depth_buffer: ALL PASSED\n"; // Report success for test runner logs.
    return 0; // Return zero exit code indicating all tests passed.
}
