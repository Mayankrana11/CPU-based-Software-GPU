/*
 * File: Shader.h
 *
 * Purpose:
 * Defines the CPU-executed vertex and fragment shader contracts and shared
 * uniform state used by SoftwareGPU.
 *
 * Responsibilities:
 * - Uniforms: model-view-projection matrix, active textures, palette pointer,
 *   UV wrap mode, alpha-test flag, distance dimming parameters, and optional
 *   depth-visualization mode.
 * - defaultVertexShader: transforms input Vertex to clip-space ClipVertex.
 * - defaultFragmentShader: samples indexed or RGBA texture (or uses vertex
 *   colour), applies alpha-test discard, and modulates by lighting + fog.
 * - packARGB helper for converting normalized/byte RGB channels to ARGB8888.
 *
 * Interfaces and dependencies:
 * - Depends on Math.h, Vertex.h, Texture.h.
 * - Non-owning pointers in Uniforms must remain valid for the duration of the
 *   draw call that references them.
 *
 * Implementation work belonging here:
 * - Struct declarations and small inline helpers; default shading logic lives
 *   in src/renderer/Shader.cpp.
 *
 * Work belonging elsewhere:
 * - Triangle traversal and depth buffering belong in Rasterizer.
 *
 * Invariants:
 * - All shaders execute strictly on the CPU.
 * - Fragment shader returns false to discard a fragment (e.g. alpha cutout);
 *   discarded fragments must not update colour or depth buffers.
 */

// Ensure this header is only included once per translation unit.
#pragma once

// Mat4 transformation matrix used in Uniforms.
#include "Math.h"
// Vertex, ClipVertex, and Fragment types for shader signatures.
#include "Vertex.h"
// IndexedTexture and RgbaTexture pointers bound in Uniforms.
#include "Texture.h"
// Fixed-width integer types (uint8_t, uint32_t).
#include <cstdint>

// SoftwareGPU core namespace.
namespace sgpu {

// Shared per-draw-call state passed to both vertex and fragment shaders.
struct Uniforms {
    // Combined model-view-projection matrix transforming object to clip space.
    Mat4 mvp = Mat4::identity();
    // Non-owning pointer to the active 8-bit paletted texture, or nullptr if unused.
    const IndexedTexture* indexedTex = nullptr;
    // Non-owning pointer to the active 32-bit ARGB texture, or nullptr if unused.
    const RgbaTexture* rgbaTex = nullptr;
    // Non-owning pointer to the active colour palette.
    const uint32_t* palette = nullptr; // Expected length: 256 ARGB8888 entries when non-null
    // True to wrap UVs modulo [0, 1]; false to clamp to texture edges.
    bool wrapUV = true;
    // True to discard transparent fragments (alpha cutout for midtextures/sprites).
    bool alphaTest = false;
    // True to apply DOOM-style distance-based light falloff.
    bool distanceDimming = false;
    // View distance at which distance dimming begins to attenuate light.
    float dimStart = 96.0f;
    // Distance span over which dimming transitions toward minimum light.
    float dimRange = 1400.0f;
    // Floor value preventing fully dimmed surfaces from becoming pitch black.
    float minLight = 0.08f;
    // Debug toggle that outputs grayscale depth instead of shaded colour.
    bool visualizeDepth = false;
    // True to ignore sector lighting and shade fragments at full brightness.
    bool fullBright = false;
    // True to invert output RGB channels for the invulnerability effect.
    bool invertColors = false; // DOOM invulnerability colormap effect
}; // struct Uniforms

// Packs 8-bit alpha, red, green, and blue channels into a single 0xAARRGGBB word.
inline uint32_t packARGB(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    // Shift each byte into its corresponding lane and bitwise-OR them together.
    return (static_cast<uint32_t>(a) << 24) | // Alpha channel in bits 31..24.
           (static_cast<uint32_t>(r) << 16) | // Red channel in bits 23..16.
           (static_cast<uint32_t>(g) << 8)  | // Green channel in bits 15..8.
           static_cast<uint32_t>(b);          // Blue channel in bits 7..0.
}

// Function pointer signature for a CPU vertex shader stage.
using VertexShaderFn = ClipVertex (*)(const Vertex& in, const Uniforms& u);
// Function pointer signature for a CPU fragment shader (returns false to discard).
using FragmentShaderFn = bool (*)(const Fragment& frag, const Uniforms& u, uint32_t& outColor);

// Built-in vertex shader multiplying vertex position by u.mvp and passing attributes.
ClipVertex defaultVertexShader(const Vertex& in, const Uniforms& u);
// Built-in fragment shader handling texture lookup, alpha test, lighting, and fog.
bool defaultFragmentShader(const Fragment& frag, const Uniforms& u, uint32_t& outColor);

} // namespace sgpu
