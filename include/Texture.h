/*
 * File: Texture.h
 *
 * Purpose:
 * Represents CPU-side 2D images sampled by the SoftwareGPU fragment stage.
 *
 * Responsibilities:
 * - Texture: abstract base class tracking dimensions and raw 8-bit data.
 * - WadFlat: DOOM 64x64 (or arbitrary) paletted flat texture (preserved).
 * - IndexedTexture: 8-bit paletted texture with optional 1-bit transparency
 *   mask, fast wrap/clamp nearest-neighbor sampling, and power-of-two fast
 *   path for DOOM walls, flats, and sprites.
 * - RgbaTexture: direct 32-bit ARGB8888 texture for standalone rendering and
 *   2D blitting through the rasterizer.
 *
 * Interfaces and dependencies:
 * - Depends on <vector>, <string>, <cstdint>.
 * - Completely independent of SDL2.
 *
 * Implementation work belonging here:
 * - Inline dimensions and lightweight accessors; sampling lives in Texture.cpp.
 *
 * Work belonging elsewhere:
 * - WAD binary decoding belongs in WadLoader; DOOM lump extraction belongs in
 *   DoomBridge.
 *
 * Invariants:
 * - Sampling an empty texture safely returns 0 (transparent black).
 * - IndexedTexture::m_opaque is either empty (fully opaque) or sized to
 *   width * height (0 = transparent, non-zero = opaque).
 */

// Ensure this header is only included once per translation unit.
#pragma once

// Contiguous byte and pixel storage.
#include <vector>
// File path strings for optional disk loading.
#include <string>
// Fixed-width integer types (uint8_t, uint32_t).
#include <cstdint>

// Abstract base class for CPU-side 8-bit texture data.
class Texture {
// Public texture interface and dimension accessors.
public:
    // Default constructor initializing an empty 0x0 texture.
    Texture() : m_width(0), m_height(0) {}
    // Virtual destructor for safe polymorphic cleanup.
    virtual ~Texture() = default;

    // Optional file loader; returns false by default when unsupported.
    virtual bool loadFromFile(const std::string& path) { (void)path; return false; }
    // Pure virtual texel sampling method returning an ARGB8888 colour.
    virtual uint32_t sample(float u, float v) const = 0;

    // Return texture width in texels.
    int getWidth() const { return m_width; }
    // Return texture height in texels.
    int getHeight() const { return m_height; }
    // Return true if dimensions are non-positive or no texel data is stored.
    bool empty() const { return m_width <= 0 || m_height <= 0 || m_data.empty(); }

// Shared dimensions and raw 8-bit texel storage accessible to subclasses.
protected:
    // Texture width in texels.
    int m_width;
    // Texture height in texels.
    int m_height;
    // Row-major raw 8-bit texel payload (typically palette indices).
    std::vector<uint8_t> m_data;
}; // class Texture

// Paletted DOOM flat texture (typically 64x64) loaded from raw WAD lump bytes.
class WadFlat : public Texture {
// Public flat loading and palette-resolved sampling interface.
public:
    // Copy raw 8-bit WAD flat bytes with explicit width and height.
    bool loadFromWad(const std::vector<uint8_t>& rawData, int width, int height);
    // Sample texel at (u, v) and resolve its index through the given ARGB8888 palette.
    uint32_t samplePaletted(float u, float v, const std::vector<uint32_t>& palette) const;
    // Unpaletted sample override returning 0 since WadFlat requires a palette.
    uint32_t sample(float u, float v) const override { (void)u; (void)v; return 0; }
}; // class WadFlat

// 8-bit indexed texture with optional 1-bit opacity mask and fast POT wrapping.
class IndexedTexture : public Texture {
// Public upload, transparency query, and sampling methods.
public:
    // Replace texel indices and optional per-texel opacity mask (0 = transparent).
    void setData(int width, int height, std::vector<uint8_t> indices,
                 std::vector<uint8_t> opaqueMask = {}); // Empty mask means fully opaque.

    // Return true if this texture carries an explicit transparency mask.
    bool hasTransparency() const { return !m_opaque.empty(); }

    // Samples texel at (u, v). Returns false if the texel is transparent or empty.
    bool sampleIndexed(float u, float v, uint8_t& outIndex, bool wrap = true) const;

    // Sample override returning an ARGB8888 representation without an external palette.
    uint32_t sample(float u, float v) const override;
    // Return a read-only pointer to the contiguous 8-bit palette index array.
    const uint8_t* getIndices() const { return m_data.data(); }
    // Return a pointer to the opacity mask, or nullptr when fully opaque.
    const uint8_t* getOpaqueMask() const { return m_opaque.empty() ? nullptr : m_opaque.data(); }

// Opacity mask and precomputed power-of-two bitmask flags.
private:
    // Optional row-major opacity flags (0 = transparent, non-zero = opaque).
    std::vector<uint8_t> m_opaque;
    // True when m_width is a power of two (enables bitmask wrapping).
    bool m_pow2W = false;
    // True when m_height is a power of two (enables bitmask wrapping).
    bool m_pow2H = false;
    // Bitmask (m_width - 1) used for fast wrapping when m_pow2W is true.
    int m_maskW = 0;
    // Bitmask (m_height - 1) used for fast wrapping when m_pow2H is true.
    int m_maskH = 0;
}; // class IndexedTexture

// Direct 32-bit ARGB8888 texture for standalone rendering and 2D blitting.
class RgbaTexture {
// Public constructors, upload helpers, sampling, and dimension queries.
public:
    // Default constructor yielding an empty 0x0 texture.
    RgbaTexture() = default;
    // Allocate storage for an RGBA texture of the given dimensions.
    RgbaTexture(int width, int height);

    // Take ownership of a row-major ARGB8888 pixel vector with new dimensions.
    void setData(int width, int height, std::vector<uint32_t> pixels);
    // Copy row-major ARGB8888 pixels from an external buffer.
    void setDataCopy(int width, int height, const uint32_t* pixels);

    // Sample the ARGB8888 texel at (u, v) with optional wrap or clamp behavior.
    uint32_t sample(float u, float v, bool wrap = true) const;

    // Return texture width in texels.
    int getWidth() const { return m_width; }
    // Return texture height in texels.
    int getHeight() const { return m_height; }
    // Return true if dimensions are non-positive or no pixels are stored.
    bool empty() const { return m_width <= 0 || m_height <= 0 || m_pixels.empty(); }

// Dimensions and backing ARGB8888 pixel array.
private:
    // Texture width in texels.
    int m_width = 0;
    // Texture height in texels.
    int m_height = 0;
    // Row-major pixels packed as 0xAARRGGBB.
    std::vector<uint32_t> m_pixels;
}; // class RgbaTexture
