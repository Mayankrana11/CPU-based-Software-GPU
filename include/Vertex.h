/*
 * File: Vertex.h
 *
 * Purpose:
 * Defines the lightweight vertex and per-fragment attribute structures passed
 * through the SoftwareGPU rendering pipeline.
 *
 * Responsibilities:
 * - Vertex: input geometry (3D position, UV, RGBA color, lighting scalar).
 * - ClipVertex: post-vertex-shader, pre-perspective-divide vertex in clip space.
 * - ScreenVertex: post-viewport-transform vertex ready for rasterization,
 *   storing reciprocal clip w (invW) for perspective-correct interpolation.
 * - Fragment: interpolated per-pixel attributes passed to the fragment shader.
 *
 * Interfaces and dependencies:
 * - Depends on include/Math.h.
 *
 * Implementation work belonging here:
 * - Plain-data structs and linear interpolation helper for ClipVertex clipping.
 *
 * Work belonging elsewhere:
 * - Vertex shading, clipping loops, and barycentric interpolation belong in
 *   Shader, GPU, and Rasterizer respectively.
 *
 * Invariants:
 * - ScreenVertex::depth is in [0, 1] where 0 is near and 1 is far.
 * - Color channels are normalized floats in [0, 1].
 */

// Ensure this header is only included once per translation unit.
#pragma once

// Vector types (Vec2, Vec3, Vec4) used by vertex attributes.
#include "Math.h"

// SoftwareGPU core namespace.
namespace sgpu {

// Input geometry vertex submitted to the vertex shader stage.
struct Vertex {
    // Object- or world-space 3D vertex position.
    Vec3 position{0.0f, 0.0f, 0.0f};
    // Texture coordinates (u, v).
    Vec2 uv{0.0f, 0.0f};
    // Per-vertex normalized RGBA color tint, defaulting to opaque white.
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    // Per-vertex lighting brightness scalar, defaulting to full intensity.
    float light = 1.0f;
}; // struct Vertex

// Post-vertex-shader vertex in homogeneous clip space prior to perspective divide.
struct ClipVertex {
    // Homogeneous clip-space position (x, y, z, w).
    Vec4 clipPos{0.0f, 0.0f, 0.0f, 1.0f};
    // Texture coordinates carried through clipping.
    Vec2 uv{0.0f, 0.0f};
    // Normalized RGBA vertex color carried through clipping.
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    // Lighting intensity scalar carried through clipping.
    float light = 1.0f;

    // Linearly interpolates all attributes between clip vertices a and b by t.
    static ClipVertex lerp(const ClipVertex& a, const ClipVertex& b, float t) {
        // Output clip vertex at the interpolated edge intersection.
        ClipVertex out;
        // Interpolate homogeneous clip-space position.
        out.clipPos = a.clipPos + (b.clipPos - a.clipPos) * t;
        // Interpolate texture coordinates.
        out.uv = a.uv + (b.uv - a.uv) * t;
        // Interpolate RGBA color channels.
        out.color = a.color + (b.color - a.color) * t;
        // Interpolate lighting scalar.
        out.light = a.light + (b.light - a.light) * t;
        // Return the newly constructed interpolated vertex.
        return out;
    }
}; // struct ClipVertex

// Post-viewport-transform vertex ready for triangle rasterization.
struct ScreenVertex {
    // Horizontal pixel coordinate in screen space.
    float x = 0.0f;
    // Vertical pixel coordinate in screen space (Y increases downward).
    float y = 0.0f;
    // Normalized depth in [0, 1], where 0 = near and 1 = far.
    float depth = 1.0f; // [0, 1], 0 = near, 1 = far
    // Reciprocal of clip-space w (1 / clip.w) for perspective-correct interpolation.
    float invW = 1.0f;  // 1 / clip.w for perspective-correct interpolation
    // Texture coordinates to interpolate across the triangle.
    Vec2 uv{0.0f, 0.0f};
    // Normalized RGBA color to interpolate across the triangle.
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    // Lighting intensity scalar to interpolate across the triangle.
    float light = 1.0f;
}; // struct ScreenVertex

// Interpolated per-pixel payload passed into the fragment shader.
struct Fragment {
    // Integer pixel column coordinate in the framebuffer.
    int x = 0;
    // Integer pixel row coordinate in the framebuffer.
    int y = 0;
    // Interpolated depth value in [0, 1].
    float depth = 1.0f;
    // Approximate view-space distance used for distance dimming/fog.
    float viewDist = 0.0f;
    // Perspective-correct interpolated texture coordinates.
    Vec2 uv{0.0f, 0.0f};
    // Perspective-correct interpolated RGBA color.
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    // Perspective-correct interpolated lighting scalar.
    float light = 1.0f;
}; // struct Fragment

} // namespace sgpu
