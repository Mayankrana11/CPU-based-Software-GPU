/*
 * File: Shader.cpp
 *
 * Purpose:
 * Implements the default CPU vertex and fragment shader routines.
 *
 * Responsibilities:
 * - Transform vertex positions by Uniforms::mvp and forward attributes.
 * - Shade fragments from IndexedTexture (via palette), RgbaTexture, or vertex
 *   colour, applying alpha cutout, sector lighting, optional distance dimming,
 *   and optional depth-buffer / invulnerability visualization.
 *
 * Interfaces and dependencies:
 * - Implements functions declared in include/Shader.h.
 *
 * Implementation work belonging here:
 * - Per-vertex transform and per-fragment colour calculation.
 *
 * Work belonging elsewhere:
 * - Interpolating attributes across a triangle belongs in Rasterizer.cpp.
 *
 * Invariants:
 * - Output colour always has alpha = 0xFF when a fragment passes.
 * - Returning false signals fragment discard (alpha test failure).
 */

#include "Shader.h" // Declares Vertex, ClipVertex, Fragment, Uniforms, and default shader prototypes.
#include <algorithm> // Provides std::max and std::clamp.
#include <cmath> // Provides standard floating-point math declarations.

namespace sgpu { // Begin software GPU namespace.

// Transform an input vertex into homogeneous clip space and pass through its attributes.
ClipVertex defaultVertexShader(const Vertex& in, const Uniforms& u) {
    ClipVertex out; // Declare output clip-space vertex.
    out.clipPos = u.mvp * Vec4(in.position, 1.0f); // Multiply 3D position (with w = 1) by the MVP matrix.
    out.uv = in.uv; // Forward texture coordinates unchanged.
    out.color = in.color; // Forward per-vertex RGBA colour unchanged.
    out.light = in.light; // Forward per-vertex sector light level unchanged.
    return out; // Return the shaded clip-space vertex.
}

// Compute the final ARGB8888 colour for a fragment; return false to discard the fragment.
bool defaultFragmentShader(const Fragment& frag, const Uniforms& u, uint32_t& outColor) {
    if (u.visualizeDepth) { // Debug mode: render linear view-space distance as grayscale.
        // Linearize viewDist slightly for readable indoor depth contrast.
        float d = clampf(1.0f - (frag.viewDist / 1600.0f), 0.0f, 1.0f); // Map distance 0..1600 to brightness 1..0 (near = white, far = black).
        uint8_t g = static_cast<uint8_t>(d * 255.0f); // Convert normalized brightness to 8-bit grayscale.
        outColor = packARGB(0xFF, g, g, g); // Pack opaque grayscale colour.
        return true; // Keep the fragment.
    }

    uint32_t baseColor = 0xFFFFFFFFu; // Default base colour to opaque white.
    if (u.indexedTex != nullptr && u.palette != nullptr) { // Path 1: palette-indexed texture sampling.
        uint8_t idx = 0; // Holds the sampled 8-bit palette index.
        if (!u.indexedTex->sampleIndexed(frag.uv.x, frag.uv.y, idx, u.wrapUV)) { // Handle transparent mask hits or invalid samples.
            if (u.alphaTest) return false; // Discard transparent fragment when alpha cutout is enabled.
            outColor = 0xFF000000u; // Otherwise draw opaque black.
            return true; // Keep the fragment.
        }
        baseColor = u.palette[idx]; // Resolve palette index to an ARGB8888 colour.
    } else if (u.rgbaTex != nullptr) { // Path 2: direct ARGB8888 texture sampling.
        baseColor = u.rgbaTex->sample(frag.uv.x, frag.uv.y, u.wrapUV); // Fetch texel colour directly.
        if (u.alphaTest && ((baseColor >> 24) & 0xFFu) < 128u) { // Check alpha channel against 50% cutout threshold.
            return false; // Discard fragment if below alpha threshold.
        }
    } else { // Path 3: untextured fragment shaded purely by interpolated vertex colour.
        uint8_t a = static_cast<uint8_t>(clampf(frag.color.w, 0.0f, 1.0f) * 255.0f); // Quantize vertex alpha to 0..255.
        if (u.alphaTest && a < 128u) return false; // Discard fragment if vertex alpha fails cutout test.
        uint8_t r = static_cast<uint8_t>(clampf(frag.color.x, 0.0f, 1.0f) * 255.0f); // Quantize vertex red to 0..255.
        uint8_t g = static_cast<uint8_t>(clampf(frag.color.y, 0.0f, 1.0f) * 255.0f); // Quantize vertex green to 0..255.
        uint8_t b = static_cast<uint8_t>(clampf(frag.color.z, 0.0f, 1.0f) * 255.0f); // Quantize vertex blue to 0..255.
        baseColor = packARGB(0xFF, r, g, b); // Pack opaque vertex colour into ARGB8888.
    }

    float r = static_cast<float>((baseColor >> 16) & 0xFFu); // Unpack red channel as float [0, 255].
    float g = static_cast<float>((baseColor >> 8) & 0xFFu); // Unpack green channel as float [0, 255].
    float b = static_cast<float>(baseColor & 0xFFu); // Unpack blue channel as float [0, 255].

    if (u.indexedTex != nullptr || u.rgbaTex != nullptr) { // Modulate textured samples by the vertex tint colour.
        r *= frag.color.x; // Multiply red channel by vertex red tint.
        g *= frag.color.y; // Multiply green channel by vertex green tint.
        b *= frag.color.z; // Multiply blue channel by vertex blue tint.
    }

    if (u.invertColors) { // Special effect (e.g. DOOM invulnerability): inverted grayscale luminance.
        float lum = 255.0f - (0.299f * r + 0.587f * g + 0.114f * b); // Compute inverted Rec. 601 luminance.
        uint8_t v = static_cast<uint8_t>(clampf(lum, 0.0f, 255.0f)); // Clamp and convert inverted luminance to uint8_t.
        outColor = packARGB(0xFF, v, v, v); // Pack opaque inverted grayscale output.
        return true; // Skip normal lighting and keep the fragment.
    }

    float shade = u.fullBright ? 1.0f : clampf(frag.light, 0.0f, 1.0f); // Use full brightness or clamped sector light level.
    if (!u.fullBright && u.distanceDimming && u.dimRange > 1.0f) { // Apply distance-based light falloff when enabled.
        float distFactor = 1.0f - clampf((frag.viewDist - u.dimStart) / u.dimRange, 0.0f, 0.72f); // Compute attenuation in [0.28, 1.0].
        // Brighter sectors resist distance darkening (mirrors DOOM's diminishing light).
        float attenuated = shade * distFactor; // Scale sector light by the distance factor.
        shade = std::max(attenuated, u.minLight * shade); // Enforce a minimum fraction of the sector's base light.
    }

    int ri = static_cast<int>(r * shade); // Apply final shade factor to red channel.
    int gi = static_cast<int>(g * shade); // Apply final shade factor to green channel.
    int bi = static_cast<int>(b * shade); // Apply final shade factor to blue channel.
    uint8_t rb = static_cast<uint8_t>(std::clamp(ri, 0, 255)); // Clamp shaded red to valid 8-bit range.
    uint8_t gb = static_cast<uint8_t>(std::clamp(gi, 0, 255)); // Clamp shaded green to valid 8-bit range.
    uint8_t bb = static_cast<uint8_t>(std::clamp(bi, 0, 255)); // Clamp shaded blue to valid 8-bit range.

    outColor = packARGB(0xFF, rb, gb, bb); // Pack final opaque ARGB8888 output colour.
    return true; // Report that the fragment passed and should be written.
}

} // namespace sgpu
