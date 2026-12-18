/*
 * File: test_rasterizer.cpp
 *
 * Purpose:
 * Deterministic unit tests for Rasterizer coverage, culling, degenerate
 * triangles, viewport clipping, texture sampling, and GPU frustum clipping.
 *
 * Responsibilities:
 * - Verify interior pixels are filled and exterior pixels remain untouched.
 * - Verify degenerate (zero-area / collinear) triangles do not crash.
 * - Verify triangles extending outside the framebuffer are safely clipped.
 * - Verify backface culling skips CW (screen-space positive-area) triangles.
 * - Verify GPU clips a triangle straddling the near plane cleanly.
 *
 * Expected results:
 * - Prints "test_rasterizer: ALL PASSED" and exits 0.
 */

#include "GPU.h" // High-level GPU pipeline (transform, clip, cull, draw).
#include "Math.h" // Vector/matrix types and degree-to-radian conversion.
#include "Rasterizer.h" // Low-level screen-space triangle rasterizer and default shader.

#include <cassert> // Runtime assertion macro for verifying pixel/math outputs.
#include <cmath> // std::fabs for floating-point tolerance checks.
#include <iostream> // std::cout for printing test completion status.

// Tests triangle interior coverage, degenerate triangles, and out-of-bounds viewport clipping.
static void testTriangleCoverageAndBounds() {
    Framebuffer fb(64, 64); // Allocate a 64x64 target framebuffer.
    fb.clear(0xFF000000u, 1.0f); // Clear color to opaque black and depth to 1.0.

    sgpu::Rasterizer r; // Instantiate the CPU triangle rasterizer.
    sgpu::Viewport vp{0, 0, 64, 64}; // Full-framebuffer viewport spanning (0,0) to (64,64).
    sgpu::RasterState rs; // Default rasterizer state.
    rs.cullMode = sgpu::CullMode::None; // Disable culling so both windings rasterize.
    sgpu::Uniforms u; // Default uniforms (no texture, vertex colors only).

    // Large triangle in the middle.
    sgpu::ScreenVertex v0{32.0f, 10.0f, 0.5f, 1.0f, {0, 0}, {1, 0, 0, 1}, 1.0f}; // Top apex vertex, solid red.
    sgpu::ScreenVertex v1{10.0f, 54.0f, 0.5f, 1.0f, {0, 1}, {1, 0, 0, 1}, 1.0f}; // Bottom-left vertex, solid red.
    sgpu::ScreenVertex v2{54.0f, 54.0f, 0.5f, 1.0f, {1, 1}, {1, 0, 0, 1}, 1.0f}; // Bottom-right vertex, solid red.

    r.drawTriangle(fb, vp, v0, v1, v2, rs, u, sgpu::defaultFragmentShader); // Rasterize the red triangle.
    assert(fb.getPixel(32, 36) == 0xFFFF0000u); // Interior pixel must be filled red.
    assert(fb.getPixel(2, 2) == 0xFF000000u); // Top-left exterior pixel must stay black.
    assert(fb.getPixel(61, 2) == 0xFF000000u); // Top-right exterior pixel must stay black.

    // Degenerate collinear triangle must not crash.
    sgpu::ScreenVertex d0{10, 10, 0.5f, 1.0f, {0, 0}, {0, 1, 0, 1}, 1.0f}; // First point along y = x diagonal.
    sgpu::ScreenVertex d1{20, 20, 0.5f, 1.0f, {0, 0}, {0, 1, 0, 1}, 1.0f}; // Second point along y = x diagonal.
    sgpu::ScreenVertex d2{30, 30, 0.5f, 1.0f, {0, 0}, {0, 1, 0, 1}, 1.0f}; // Third point along y = x diagonal (zero area).
    r.drawTriangle(fb, vp, d0, d1, d2, rs, u, sgpu::defaultFragmentShader); // Must safely skip without dividing by zero.

    // Triangle extending well beyond framebuffer bounds.
    fb.clear(0xFF000000u, 1.0f); // Reset framebuffer to black before clipping test.
    sgpu::ScreenVertex b0{-50, -50, 0.5f, 1.0f, {0, 0}, {0, 0, 1, 1}, 1.0f}; // Off-screen top-left vertex, solid blue.
    sgpu::ScreenVertex b1{-50, 200, 0.5f, 1.0f, {0, 0}, {0, 0, 1, 1}, 1.0f}; // Off-screen bottom-left vertex, solid blue.
    sgpu::ScreenVertex b2{200, -50, 0.5f, 1.0f, {0, 0}, {0, 0, 1, 1}, 1.0f}; // Off-screen top-right vertex, solid blue.
    r.drawTriangle(fb, vp, b0, b1, b2, rs, u, sgpu::defaultFragmentShader); // Bounding box must clamp safely to viewport.
    assert(fb.getPixel(0, 0) == 0xFF0000FFu); // Clipped top-left corner lies inside triangle and must be blue.
}

// Tests 3D backface culling by winding order and near-plane frustum clipping via sgpu::GPU.
static void testBackfaceCullingAndClipping() {
    sgpu::GPU gpu(64, 64); // Create a 64x64 GPU context.
    sgpu::Mat4 view = sgpu::Mat4::lookAt({0, 0, 5}, {0, 0, 0}, {0, 1, 0}); // Camera at z=5 looking toward origin, +Y up.
    sgpu::Mat4 proj = sgpu::Mat4::perspective(60.0f * sgpu::DEG_TO_RAD, 1.0f, 1.0f, 100.0f); // 60-deg FOV, 1:1 aspect, near=1, far=100.

    sgpu::Uniforms u; // Uniform block for MVP matrix.
    u.mvp = proj * view; // Combine projection and view matrices (identity model).
    gpu.setUniforms(u); // Upload uniforms to the GPU state.

    sgpu::RasterState rs; // Configure raster state.
    rs.cullMode = sgpu::CullMode::Back; // Enable backface culling (keep CCW front faces).
    gpu.setRasterState(rs); // Apply raster state to the GPU.

    // CCW in world space facing +Z (toward camera): visible.
    sgpu::Vertex a{{0, 1, 0}, {0, 0}, {0, 1, 0, 1}, 1.0f}; // Top vertex at (0, 1, 0), solid green.
    sgpu::Vertex b{{-1, -1, 0}, {0, 0}, {0, 1, 0, 1}, 1.0f}; // Bottom-left vertex at (-1, -1, 0), solid green.
    sgpu::Vertex c{{1, -1, 0}, {0, 0}, {0, 1, 0, 1}, 1.0f}; // Bottom-right vertex at (1, -1, 0), solid green.

    gpu.clear(0xFF000000u, 1.0f); // Clear GPU framebuffer to black and far depth.
    gpu.drawTriangle(a, b, c); // Draw front-facing CCW triangle.
    assert(gpu.getFramebuffer().getPixel(32, 32) == 0xFF00FF00u); // Center pixel must be green (not culled).

    // Reversed winding (CW facing camera): culled.
    gpu.clear(0xFF000000u, 1.0f); // Clear framebuffer before testing reversed winding.
    gpu.drawTriangle(a, c, b); // Draw back-facing CW triangle.
    assert(gpu.getFramebuffer().getPixel(32, 32) == 0xFF000000u); // Center pixel must remain black (culled).

    // Triangle straddling the near plane (camera at z=5, near=1 -> plane z=4).
    gpu.clear(0xFF000000u, 1.0f); // Clear framebuffer before near-plane clip test.
    rs.cullMode = sgpu::CullMode::None; // Disable culling to focus strictly on clipping.
    gpu.setRasterState(rs); // Apply updated raster state.
    sgpu::Vertex n0{{0, 2, 0}, {0, 0}, {1, 1, 0, 1}, 1.0f}; // In-front top vertex, solid yellow.
    sgpu::Vertex n1{{-2, -2, 0}, {0, 0}, {1, 1, 0, 1}, 1.0f}; // In-front bottom-left vertex, solid yellow.
    sgpu::Vertex n2{{2, -2, 6}, {0, 0}, {1, 1, 0, 1}, 1.0f}; // Behind camera
    gpu.drawTriangle(n0, n1, n2); // GPU must clip n2 against the near plane and draw the visible portion.
    assert(gpu.getFramebuffer().getPixel(32, 32) == 0xFFFFFF00u); // Center pixel must be yellow after clipping.
}

// Sanity-checks right-handed cross product and translation matrix multiplication.
static void testMathBasics() {
    sgpu::Vec3 x{1, 0, 0}; // Unit +X axis vector.
    sgpu::Vec3 y{0, 1, 0}; // Unit +Y axis vector.
    sgpu::Vec3 z = x.cross(y); // Cross product should yield unit +Z in a right-handed basis.
    assert(std::fabs(z.x) < 1e-5f && std::fabs(z.y) < 1e-5f && std::fabs(z.z - 1.0f) < 1e-5f); // Check (0, 0, 1) within epsilon.

    sgpu::Mat4 t = sgpu::Mat4::translate({2, 3, 4}); // Translation matrix shifting by (+2, +3, +4).
    sgpu::Vec4 p = t * sgpu::Vec4{1, 1, 1, 1}; // Transform homogeneous point (1, 1, 1, 1).
    assert(std::fabs(p.x - 3.0f) < 1e-5f && std::fabs(p.y - 4.0f) < 1e-5f && std::fabs(p.z - 5.0f) < 1e-5f); // Expect (3, 4, 5).
}

// Entry point that runs all math, rasterizer, culling, and clipping unit tests.
int main() {
    testMathBasics(); // Verify core Vec3/Mat4 math helpers.
    testTriangleCoverageAndBounds(); // Verify triangle coverage, degeneracy, and viewport bounds.
    testBackfaceCullingAndClipping(); // Verify backface culling and near-plane clipping.
    std::cout << "test_rasterizer: ALL PASSED\n"; // Report success for test runner logs.
    return 0; // Return zero exit code indicating all tests passed.
}
